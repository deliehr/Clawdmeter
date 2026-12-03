//! GitLab pipelines for the device's second page.
//!
//! One GraphQL request reads the projects the token's user is a member of,
//! most recently active first, each with its newest pipeline and that
//! pipeline's stages. The projects whose pipelines ran last go to the device
//! as their own write, `{"gl":[["name","sswr"],…]}`, never mixed with usage:
//! one status code per stage (`firmware/src/gitlab.h`).
//!
//! Configured at build time, never in a file: `CLAWDMETER_GITLAB_TOKEN` (a
//! personal access token with `read_api`) and `CLAWDMETER_GITLAB_URL`
//! (default `https://gitlab.com`), set by `tools/build_gitlab_app.sh`.
//! Without a token nothing here runs. A failed poll keeps the last pipelines: no data is never an
//! empty list.

use std::fmt;
use std::time::Duration;

use serde_json::{json, Value};

/// The JSON key the firmware's GitLab parser reads (`doc["gl"]`).
pub const GITLAB_KEYS: &[&str] = &["gl"];

/// What the firmware keeps (`GL_MAX_PROJECTS`, `GL_MAX_STAGES`,
/// `GL_NAME_LEN - 1`).
pub const MAX_PROJECTS: usize = 8;
const MAX_STAGES: usize = 10;
const MAX_NAME_BYTES: usize = 39;

const DEFAULT_URL: &str = "https://gitlab.com";
const BUILD_TOKEN: Option<&str> = option_env!("CLAWDMETER_GITLAB_TOKEN");
const BUILD_URL: Option<&str> = option_env!("CLAWDMETER_GITLAB_URL");
const PROJECTS_SCANNED: u32 = 20;
const HTTP_TIMEOUT: Duration = Duration::from_secs(20);

const POLL_IDLE_SECS: i64 = 60;
const POLL_ACTIVE_SECS: i64 = 15;
const MAX_BACKOFF_SECS: i64 = 15 * 60;
/// Resent unchanged this often, so the device can tell live data from old
/// (it dims the page after two missed resends).
const RESEND_SECS: i64 = 5 * 60;

const QUERY: &str = "query($first: Int!) { projects(membership: true, sort: \"latest_activity_desc\", first: $first) \
{ nodes { name pipelines(first: 1) { nodes { createdAt status detailedStatus { group } \
stages { nodes { status detailedStatus { group } } } } } } } }";

/// Where to read pipelines, and with what.
#[derive(Clone, PartialEq, Eq)]
pub struct GitlabConfig {
    /// The instance's base URL, without a trailing slash.
    pub url: String,
    /// A personal access token (`read_api`).
    pub token: String,
}

impl fmt::Debug for GitlabConfig {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("GitlabConfig").field("url", &self.url).field("token", &"<redacted>").finish()
    }
}

impl GitlabConfig {
    /// The token and URL this binary was built with; `None` without a token.
    pub fn built_in() -> Option<Self> {
        Self::new(BUILD_URL, BUILD_TOKEN)
    }

    fn new(url: Option<&str>, token: Option<&str>) -> Option<Self> {
        let token = token.map(str::trim).filter(|t| !t.is_empty())?;
        let url = url.map(str::trim).filter(|u| !u.is_empty()).unwrap_or(DEFAULT_URL);
        Some(GitlabConfig { url: url.trim_end_matches('/').to_owned(), token: token.to_owned() })
    }
}

/// A stage's status, as the device draws it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum StageStatus {
    /// Green check.
    Success,
    /// Orange: passed, with allowed failures.
    Warning,
    /// Red cross.
    Failed,
    /// Blue, spinning.
    Running,
    /// Orange pause: created, pending, preparing, waiting.
    Pending,
    /// Grey slash.
    Canceled,
    /// Grey double chevron.
    Skipped,
    /// Grey chevron: manual or scheduled.
    Manual,
}

impl StageStatus {
    /// From a `detailedStatus.group` (or a bare status), as GitLab spells
    /// them (`success-with-warnings`, `waiting-for-resource`, …).
    pub fn from_group(group: &str) -> Self {
        let g = group.to_ascii_lowercase().replace('_', "-");
        match g.as_str() {
            "success-with-warnings" => Self::Warning,
            "success" | "passed" => Self::Success,
            "failed" => Self::Failed,
            "running" | "canceling" => Self::Running,
            "canceled" | "cancelled" => Self::Canceled,
            "skipped" => Self::Skipped,
            "manual" | "scheduled" => Self::Manual,
            _ => Self::Pending,
        }
    }

    /// The firmware's one-letter code.
    pub fn code(self) -> char {
        match self {
            Self::Success => 's',
            Self::Warning => 'w',
            Self::Failed => 'f',
            Self::Running => 'r',
            Self::Pending => 'p',
            Self::Canceled => 'c',
            Self::Skipped => 'k',
            Self::Manual => 'm',
        }
    }

    fn is_active(self) -> bool {
        matches!(self, Self::Running | Self::Pending)
    }
}

/// A project's newest pipeline.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ProjectPipeline {
    /// The project's name (not its path).
    pub name: String,
    /// When the pipeline was created (RFC 3339, as GitLab sends it).
    pub created_at: String,
    /// Its stages, in order.
    pub stages: Vec<StageStatus>,
}

/// Why a poll brought no pipelines.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum GitlabError {
    /// No answer (network, DNS, TLS, timeout).
    Offline(String),
    /// 401/403: the token is wrong, expired or lacks `read_api`.
    Unauthorized,
    /// Any other HTTP status.
    Http(u16),
    /// A 200 that isn't the expected GraphQL answer.
    BadResponse(String),
}

impl fmt::Display for GitlabError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Offline(e) => write!(f, "GitLab unreachable: {e}"),
            Self::Unauthorized => write!(f, "GitLab refused the token (needs read_api)"),
            Self::Http(s) => write!(f, "GitLab answered HTTP {s}"),
            Self::BadResponse(e) => write!(f, "unexpected GitLab answer: {e}"),
        }
    }
}

fn stage_status(node: &Value) -> StageStatus {
    let group = node.pointer("/detailedStatus/group").and_then(Value::as_str);
    let status = node.get("status").and_then(Value::as_str);
    StageStatus::from_group(group.or(status).unwrap_or(""))
}

/// The projects with a pipeline, newest pipeline first, at most
/// [`MAX_PROJECTS`].
pub fn parse_response(body: &str) -> Result<Vec<ProjectPipeline>, GitlabError> {
    let v: Value = serde_json::from_str(body).map_err(|e| GitlabError::BadResponse(e.to_string()))?;
    if let Some(msg) = v.pointer("/errors/0/message").and_then(Value::as_str) {
        return Err(GitlabError::BadResponse(msg.to_owned()));
    }
    let projects = v
        .pointer("/data/projects/nodes")
        .and_then(Value::as_array)
        .ok_or_else(|| GitlabError::BadResponse("no data.projects.nodes".into()))?;
    let mut out: Vec<ProjectPipeline> = projects
        .iter()
        .filter_map(|p| {
            let name = p.get("name")?.as_str()?;
            let pipeline = p.pointer("/pipelines/nodes/0")?;
            let stages = pipeline
                .pointer("/stages/nodes")
                .and_then(Value::as_array)
                .map(|s| s.iter().map(stage_status).collect::<Vec<_>>())
                .filter(|s| !s.is_empty())
                .unwrap_or_else(|| vec![stage_status(pipeline)]);
            Some(ProjectPipeline {
                name: name.to_owned(),
                created_at: pipeline.get("createdAt").and_then(Value::as_str).unwrap_or("").to_owned(),
                stages,
            })
        })
        .collect();
    out.sort_by(|a, b| b.created_at.cmp(&a.created_at));
    out.truncate(MAX_PROJECTS);
    Ok(out)
}

/// Read the pipelines (blocking).
pub fn fetch(cfg: &GitlabConfig) -> Result<Vec<ProjectPipeline>, GitlabError> {
    let agent: ureq::Agent =
        ureq::Agent::config_builder().http_status_as_error(false).timeout_global(Some(HTTP_TIMEOUT)).build().into();
    let body = json!({ "query": QUERY, "variables": { "first": PROJECTS_SCANNED } }).to_string();
    let mut resp = agent
        .post(&format!("{}/api/graphql", cfg.url))
        .header("Authorization", &format!("Bearer {}", cfg.token))
        .header("Content-Type", "application/json")
        .header("User-Agent", &crate::oauth::user_agent())
        .send(body.as_bytes())
        .map_err(|e| GitlabError::Offline(e.to_string()))?;
    match resp.status().as_u16() {
        200..=299 => parse_response(&resp.body_mut().read_to_string().unwrap_or_default()),
        401 | 403 => Err(GitlabError::Unauthorized),
        s => Err(GitlabError::Http(s)),
    }
}

/// The device's fonts are ASCII: German letters are spelled out, anything
/// else becomes `?`.
fn device_name(name: &str) -> String {
    let mut out = String::new();
    for c in name.chars() {
        let s = match c {
            'ä' => "ae",
            'ö' => "oe",
            'ü' => "ue",
            'Ä' => "Ae",
            'Ö' => "Oe",
            'Ü' => "Ue",
            'ß' => "ss",
            c if c.is_ascii_graphic() || c == ' ' => {
                out.push(c);
                continue;
            }
            _ => "?",
        };
        out.push_str(s);
    }
    out.truncate(MAX_NAME_BYTES);
    out
}

/// The `gl` write, dropping the oldest projects until it fits `max_len`.
pub fn encode(pipelines: &[ProjectPipeline], max_len: usize) -> Vec<u8> {
    let rows: Vec<Value> = pipelines
        .iter()
        .take(MAX_PROJECTS)
        .map(|p| {
            let codes: String = p.stages.iter().take(MAX_STAGES).map(|s| s.code()).collect();
            json!([device_name(&p.name), codes])
        })
        .collect();
    for n in (0..=rows.len()).rev() {
        let bytes = json!({ "gl": &rows[..n] }).to_string().into_bytes();
        if bytes.len() <= max_len {
            return bytes;
        }
    }
    br#"{"gl":[]}"#.to_vec()
}

/// When to poll GitLab and when to write the device: I/O-free, driven by
/// the daemon like the engine.
#[derive(Debug, Default)]
pub struct GitlabSync {
    pipelines: Option<Vec<ProjectPipeline>>,
    last_poll_at: Option<i64>,
    failures: u32,
    unsent: bool,
    last_sent_at: Option<i64>,
}

impl GitlabSync {
    fn poll_interval(&self) -> i64 {
        if self.failures > 0 {
            return (POLL_IDLE_SECS << self.failures.min(4)).min(MAX_BACKOFF_SECS);
        }
        let active = self.pipelines.iter().flatten().any(|p| p.stages.iter().any(|s| s.is_active()));
        if active {
            POLL_ACTIVE_SECS
        } else {
            POLL_IDLE_SECS
        }
    }

    /// True when a poll should start now; marks it started.
    pub fn begin_poll(&mut self, now: i64) -> bool {
        if self.last_poll_at.is_some_and(|at| now - at < self.poll_interval()) {
            return false;
        }
        self.last_poll_at = Some(now);
        true
    }

    /// A poll's outcome. A failure keeps the last pipelines and backs off.
    pub fn on_result(&mut self, result: Result<Vec<ProjectPipeline>, GitlabError>) {
        match result {
            Ok(p) => {
                self.failures = 0;
                if self.pipelines.as_ref() != Some(&p) {
                    self.unsent = true;
                }
                self.pipelines = Some(p);
            }
            Err(_) => self.failures = self.failures.saturating_add(1),
        }
    }

    /// A new link: the device may have restarted, so it gets them again.
    pub fn on_connected(&mut self) {
        self.unsent = self.pipelines.is_some();
    }

    /// The write due now, if any.
    pub fn next_write(&self, now: i64, max_len: usize) -> Option<Vec<u8>> {
        let p = self.pipelines.as_ref()?;
        let due = self.unsent || self.last_sent_at.is_none_or(|at| now - at >= RESEND_SECS);
        due.then(|| encode(p, max_len))
    }

    /// The write from [`next_write`](Self::next_write) reached the device.
    pub fn mark_written(&mut self, now: i64) {
        self.unsent = false;
        self.last_sent_at = Some(now);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const FIXTURE: &str = include_str!("../tests/fixtures/gitlab_projects.json");

    fn pipeline(name: &str, created_at: &str, codes: &str) -> ProjectPipeline {
        let stages = codes
            .chars()
            .map(|c| match c {
                's' => StageStatus::Success,
                'r' => StageStatus::Running,
                'f' => StageStatus::Failed,
                _ => StageStatus::Pending,
            })
            .collect();
        ProjectPipeline { name: name.into(), created_at: created_at.into(), stages }
    }

    #[test]
    fn config_needs_a_token() {
        assert_eq!(GitlabConfig::new(Some("https://git.example.com/"), None), None);
        assert_eq!(GitlabConfig::new(None, Some("  ")), None);
        let c = GitlabConfig::new(Some("https://git.example.com/"), Some("glpat-x")).unwrap();
        assert_eq!(c.url, "https://git.example.com");
        let c = GitlabConfig::new(Some(""), Some("glpat-y\n")).unwrap();
        assert_eq!((c.url.as_str(), c.token.as_str()), ("https://gitlab.com", "glpat-y"));
        assert!(!format!("{c:?}").contains("glpat"));
    }

    #[test]
    fn status_groups() {
        use StageStatus::*;
        let cases = [
            ("success", Success),
            ("success-with-warnings", Warning),
            ("failed", Failed),
            ("running", Running),
            ("pending", Pending),
            ("created", Pending),
            ("waiting-for-resource", Pending),
            ("WAITING_FOR_RESOURCE", Pending),
            ("canceled", Canceled),
            ("skipped", Skipped),
            ("manual", Manual),
            ("scheduled", Manual),
        ];
        for (g, want) in cases {
            assert_eq!(StageStatus::from_group(g), want, "{g}");
        }
    }

    #[test]
    fn parses_newest_pipelines_first() {
        let p = parse_response(FIXTURE).unwrap();
        let names: Vec<&str> = p.iter().map(|p| p.name.as_str()).collect();
        assert_eq!(names, ["billing-service", "clawdmeter", "infra", "legacy"]);
        let codes: Vec<String> = p.iter().map(|p| p.stages.iter().map(|s| s.code()).collect()).collect();
        assert_eq!(codes, ["ssrp", "wss", "sf", "c"]);
    }

    #[test]
    fn graphql_errors_are_errors() {
        let e = parse_response(r#"{"errors":[{"message":"Query has complexity of 300"}]}"#).unwrap_err();
        assert_eq!(e, GitlabError::BadResponse("Query has complexity of 300".into()));
        assert!(parse_response("<html>").is_err());
    }

    #[test]
    fn encodes_for_the_firmware() {
        let p = [pipeline("Kühlschrank-App", "2026-12-03T10:00:00Z", "srf")];
        assert_eq!(String::from_utf8(encode(&p, 500)).unwrap(), r#"{"gl":[["Kuehlschrank-App","srf"]]}"#);
    }

    #[test]
    fn encode_drops_oldest_to_fit() {
        let p: Vec<_> = (0..8).map(|i| pipeline(&"x".repeat(60), &format!("2026-12-0{i}"), "ssssssssssss")).collect();
        let full = encode(&p, 10_000);
        assert!(full.len() > 300);
        let fitted = encode(&p, 300);
        assert!(fitted.len() <= 300);
        let v: Value = serde_json::from_slice(&fitted).unwrap();
        let rows = v["gl"].as_array().unwrap();
        assert!(!rows.is_empty() && rows.len() < 8);
        assert_eq!(rows[0][0].as_str().unwrap().len(), MAX_NAME_BYTES);
        assert_eq!(rows[0][1].as_str().unwrap().len(), MAX_STAGES);
    }

    #[test]
    fn sync_polls_writes_and_resends() {
        let mut s = GitlabSync::default();
        assert!(s.begin_poll(0));
        assert!(!s.begin_poll(10));
        assert_eq!(s.next_write(0, 500), None, "nothing known, nothing sent");

        s.on_result(Ok(vec![pipeline("a", "t", "s")]));
        let w = s.next_write(1, 500).unwrap();
        s.mark_written(1);
        assert_eq!(s.next_write(2, 500), None);
        assert!(s.begin_poll(POLL_IDLE_SECS));

        s.on_result(Ok(vec![pipeline("a", "t", "s")]));
        assert_eq!(s.next_write(70, 500), None, "unchanged: no write");
        assert_eq!(s.next_write(1 + RESEND_SECS, 500), Some(w.clone()), "but resent");

        s.on_connected();
        assert_eq!(s.next_write(80, 500), Some(w));
    }

    #[test]
    fn sync_polls_faster_while_running() {
        let mut s = GitlabSync::default();
        s.begin_poll(0);
        s.on_result(Ok(vec![pipeline("a", "t", "sr")]));
        assert!(s.begin_poll(POLL_ACTIVE_SECS));
    }

    #[test]
    fn a_failure_keeps_the_pipelines_and_backs_off() {
        let mut s = GitlabSync::default();
        s.begin_poll(0);
        s.on_result(Ok(vec![pipeline("a", "t", "s")]));
        s.mark_written(0);
        s.begin_poll(60);
        s.on_result(Err(GitlabError::Unauthorized));
        assert!(!s.begin_poll(60 + POLL_IDLE_SECS), "backing off");
        assert!(s.begin_poll(60 + 2 * POLL_IDLE_SECS));
        assert!(s.next_write(RESEND_SECS, 500).is_some(), "the last pipelines are still resent");
    }
}
