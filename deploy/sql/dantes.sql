-- Dantes sweep results. Idempotent: safe to run on every deploy.
CREATE SCHEMA IF NOT EXISTS dantes;

CREATE TABLE IF NOT EXISTS dantes.sweeps (
    sweep_id   TEXT PRIMARY KEY,
    name       TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL,
    spec       JSONB NOT NULL DEFAULT '{}'::jsonb,
    n_tasks    INTEGER NOT NULL,
    status     TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS dantes.runs (
    sweep_id TEXT NOT NULL REFERENCES dantes.sweeps (sweep_id) ON DELETE CASCADE,
    idx      INTEGER NOT NULL,
    run_id   TEXT,
    strategy TEXT,
    params   JSONB NOT NULL DEFAULT '{}'::jsonb,
    product  TEXT,
    bar      TEXT,
    start_ts TIMESTAMPTZ,
    end_ts   TIMESTAMPTZ,
    status   TEXT NOT NULL,
    metrics  JSONB NOT NULL DEFAULT '{}'::jsonb,
    PRIMARY KEY (sweep_id, idx)
);

CREATE INDEX IF NOT EXISTS runs_sweep_status_idx ON dantes.runs (sweep_id, status);
