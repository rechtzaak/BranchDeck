"""Exercise the Git + Vite commands against a disposable repository.

Requires Git, Node and npm. Uses the public npm registry for demo dependencies.
This is not a native Windows GUI or Windows process-supervision test.
"""
from pathlib import Path
import os
import shutil
import socket
import subprocess
import tempfile
import time
from urllib.request import build_opener, ProxyHandler

demo = Path(__file__).resolve().parents[1] / "demo"
npm = shutil.which("npm.cmd" if os.name == "nt" else "npm")
node = shutil.which("node")
assert node and npm

def git(folder, *args):
    return subprocess.check_output(
        ["git", "-C", str(folder), "-c", "user.name=BranchDeck Test",
         "-c", "user.email=test@example.invalid", *args], text=True,
    ).strip()

def ports():
    with socket.socket() as a, socket.socket() as b:
        for s in (a, b):
            s.bind(("127.0.0.1", 0))
        return a.getsockname()[1], b.getsockname()[1]

def wait(port, proc, expected):
    end = time.monotonic() + 15
    opener = build_opener(ProxyHandler({}))
    while time.monotonic() < end:
        if proc.poll() is not None:
            raise RuntimeError(f"Vite exited early with code {proc.returncode}")
        try:
            with opener.open(f"http://127.0.0.1:{port}/", timeout=1) as page:
                assert expected in page.read().decode()
                return
        except OSError:
            time.sleep(.15)
    raise RuntimeError(f"Vite on port {port} did not become ready")

with tempfile.TemporaryDirectory(prefix="bd-e2e-") as raw:
    root = Path(raw)
    repo = root / "demo repo"
    shutil.copytree(demo, repo)
    git(repo, "init", "-b", "main")
    git(repo, "add", "--", ".")
    git(repo, "commit", "-m", "baseline")
    git(repo, "switch", "-c", "feature/checkout")
    html = repo / "index.html"
    html.write_text(html.read_text().replace("Checkout: standard", "Checkout: express"))
    git(repo, "commit", "-am", "experiment")
    git(repo, "switch", "main")
    (repo / "local-only.txt").write_text("keep my uncommitted file")
    before = git(repo, "status", "--porcelain")
    selection = git(repo, "--no-optional-locks", "for-each-ref", "--sort=refname",
                    "--format=%(objectname)%09%(refname:strip=2)", "refs/heads/")
    commits = {name: commit for commit, name in (line.split("\t") for line in selection.splitlines())}
    active = []
    try:
        for (i, ref, expected), port in zip(
            [(0, "main", "Checkout: standard"), (1, "feature/checkout", "Checkout: express")], ports()
        ):
            checkout = root / f"slot {i}"
            git(repo, "-c", "core.fsmonitor=false", "worktree", "add",
                "--detach", "--", str(checkout), commits[ref])
            assert git(checkout, "rev-parse", "HEAD") == commits[ref]
            assert not (checkout / "local-only.txt").exists()
            subprocess.run([npm, "ci", "--ignore-scripts", "--no-audit", "--no-fund"],
                           cwd=checkout, check=True, timeout=100)
            process = subprocess.Popen(
                [node, str(checkout / "node_modules/vite/bin/vite.js"), "--host",
                 "127.0.0.1", "--port", str(port), "--strictPort"],
                cwd=checkout,
            )
            active.append((process, port, expected))
        for process, port, expected in active:
            wait(port, process, expected)
        assert before == git(repo, "status", "--porcelain")
        assert git(repo, "branch", "--show-current") == "main"
    finally:
        for process, _, _ in active:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
print("Two isolated snapshots served distinct pages; original checkout unchanged.")
