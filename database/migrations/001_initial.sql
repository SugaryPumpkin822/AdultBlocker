CREATE TABLE domain_rules(
  domain TEXT NOT NULL, list TEXT NOT NULL CHECK(list IN('allow','block')),
  category TEXT, source TEXT NOT NULL DEFAULT 'user',
  PRIMARY KEY(domain, list)) WITHOUT ROWID;
CREATE TABLE settings(key TEXT PRIMARY KEY, value TEXT NOT NULL);
CREATE TABLE policies(category TEXT PRIMARY KEY, action TEXT NOT NULL CHECK(action IN('ALLOW','BLOCK','REVIEW')));
CREATE TABLE model_versions(version TEXT PRIMARY KEY, sha256 TEXT NOT NULL, installed_at INTEGER NOT NULL DEFAULT(unixepoch()));
CREATE TABLE classification_cache(
  domain TEXT PRIMARY KEY, category TEXT NOT NULL,
  confidence REAL NOT NULL CHECK(confidence BETWEEN 0 AND 1),
  model_version TEXT NOT NULL REFERENCES model_versions(version) ON DELETE CASCADE,
  expires_at INTEGER NOT NULL);
CREATE INDEX cache_expiry ON classification_cache(expires_at);
CREATE TABLE logs(id INTEGER PRIMARY KEY, at INTEGER NOT NULL DEFAULT(unixepoch()), kind TEXT NOT NULL, message TEXT NOT NULL);
CREATE INDEX logs_at ON logs(at);
CREATE TABLE config_history(id INTEGER PRIMARY KEY, at INTEGER NOT NULL DEFAULT(unixepoch()), config_json TEXT NOT NULL);
CREATE TABLE website_reports(
  id INTEGER PRIMARY KEY, domain TEXT NOT NULL,
  category TEXT NOT NULL CHECK(category IN('adult_content','explicit_imagery','adult_services','suspicious_redirect','incorrect_classification','other')),
  comment TEXT CHECK(length(comment) <= 1000),
  submitted_at INTEGER NOT NULL DEFAULT(unixepoch()),
  status TEXT NOT NULL DEFAULT 'PENDING' CHECK(status IN('PENDING','UNDER_REVIEW','APPROVED','REJECTED','DUPLICATE')),
  reviewed_at INTEGER, decision TEXT, confidence REAL);
CREATE UNIQUE INDEX one_open_report ON website_reports(domain, category) WHERE status IN('PENDING','UNDER_REVIEW');
