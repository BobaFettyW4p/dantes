from dantes_cli import cli


def test_publish_requires_dsn(monkeypatch, capsys):
    monkeypatch.delenv("DANTES_PG_DSN", raising=False)
    assert cli.main(["publish", "sw1"]) == 2
    assert "DANTES_PG_DSN" in capsys.readouterr().err
