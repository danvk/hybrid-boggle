import json
import random
import shutil
import subprocess
import sys

import pytest

from boggle import break_all
from boggle.break_all import parse_shard
from boggle.cloud_storage import parse_cloud_path


def test_parse_shard():
    assert parse_shard("0/1") == (0, 1)
    assert parse_shard("3/10") == (3, 10)
    for bad in ("1", "3/3", "-1/3", "a/b"):
        with pytest.raises(ValueError):
            parse_shard(bad)


def test_parse_cloud_path():
    assert parse_cloud_path("s3://bucket/a/b/") == ("s3", "bucket", "a/b")
    assert parse_cloud_path("gs://bucket") == ("gs", "bucket", "")
    for bad in ("bucket/path", "http://bucket/path", "s3:///path"):
        with pytest.raises(ValueError):
            parse_cloud_path(bad)


def run_break_all(output_base, *args):
    """Run break_all on random 3x3 classes and return the IDs that it broke."""
    subprocess.run(
        [
            *(sys.executable, "-m", "boggle.break_all"),
            *("bdfgjvwxz aeiou lnrsy chkmpt", "1000", "--size", "33"),
            *("--dictionary", "testdata/boggle-words-9.txt"),
            *("--max_boards", "20", "--output_base", str(output_base), *args),
        ],
        check=True,
    )
    with open(f"{output_base}-1.ndjson") as f:
        return [json.loads(line)["id"] for line in f]


def test_shard_and_resume(tmp_path):
    shards = [
        run_break_all(tmp_path / f"shard{i}", "--shard", f"{i}/3") for i in range(3)
    ]
    assert [len(ids) for ids in shards] == [7, 7, 6]

    # The shards use random_seed=0, so together they should break the same classes.
    resume = ("--resume_from", str(tmp_path / "shard[01]-1.ndjson"))
    rest = run_break_all(tmp_path / "rest", "--random_seed", "0", *resume)
    assert sorted(rest) == sorted(shards[2])
    assert len({*shards[0], *shards[1], *shards[2]}) == 20


def test_resume_shard_from_cloud(tmp_path, monkeypatch):
    """A retried shard should finish its own classes, not break a different set."""
    cloud = tmp_path / "cloud"
    cloud.mkdir()

    def fake_download_dir(_cloud_path, local_dir):
        for path in cloud.iterdir():
            random.randbytes(1000)  # boto3 uses the global generator, too
            shutil.copy(path, local_dir)

    monkeypatch.setattr(break_all, "download_dir", fake_download_dir)
    monkeypatch.setattr(break_all, "upload", lambda *_: None)

    def run(name):
        output_base = tmp_path / name
        argv = [
            *("break_all", "bdfgjvwxz aeiou lnrsy chkmpt", "1000", "--size", "33"),
            *("--dictionary", "testdata/boggle-words-9.txt", "--max_boards", "20"),
            *("--shard", "1/3", "--cloud_path", "s3://bucket/run"),
            *("--output_base", str(output_base)),
        ]
        monkeypatch.setattr(sys, "argv", argv)
        break_all.main()
        return (tmp_path / f"{name}-1.ndjson").read_text().splitlines(keepends=True)

    first = run("first")
    assert len(first) == 7
    (cloud / "partial.ndjson").write_text("".join(first[:3]))
    second = run("second")
    assert [json.loads(x)["id"] for x in second] == [
        json.loads(x)["id"] for x in first[3:]
    ]
