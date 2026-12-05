# BranchDeck

Run two local Git branches side by side without switching your current checkout. BranchDeck is a native Windows x64 worktree launcher built with C++, Win32, Direct3D 11 and Dear ImGui.

## Quick start

Requirements: Windows 10/11 x64, Git for Windows and a standard Windows installation of Node.js with npm on PATH. The bundled Vite demo needs Node.js 20.19+ or 22.12+. The executable is unsigned.

1. Extract the Windows ZIP and start `BranchDeck.exe`. Select a **trusted** local Git repository with a Vite app at its root and a checked-in `package-lock.json`.
2. Select a local branch in each card and click **Prepare checkout**. Each card gets a detached snapshot of the commit shown, without switching or modifying your main working tree. To use newer commits later, clear the slots, refresh the branch list, and prepare new snapshots.
3. Click **Install deps** for each card. This runs `npm ci` with lifecycle scripts, audit and funding messages disabled. It downloads the project's locked dependencies unless already cached. Some projects that need installation scripts are outside v0.1's scope.
4. Click **Start** on each card. Wait for Vite's ready message in the live log, then choose **Open browser**. Defaults are `127.0.0.1:5173` and `127.0.0.1:5174`. Ports can be changed before starting. The server is loopback-only by default and won't silently pick another port.

**Try it without your own project:** In a PowerShell prompt opened in the extracted folder, run `./tools/New-Demo.ps1`. Then pick the generated `branchdeck-demo` folder, assign `main` to A and `feature/checkout` to B, and follow steps 2–4.

## Boundaries

v0.1 supports committed local branches, root-level npm/Vite projects, and plain HTTP at the root URL. It does not import uncommitted changes, copy secrets or ignored files from your original checkout, fetch remote branches, bootstrap submodules, or run arbitrary shell commands. App-specific services such as databases and caches are **not** isolated. A worktree is not a security sandbox: running Vite executes code from that branch under your Windows account.

Stopping a server or closing BranchDeck stops the child process group BranchDeck created. It does not delete your checkouts. **Clear slot (keep files)** discards the card, not the files. Checkouts live in `%LOCALAPPDATA%\BranchDeck\checkouts`. Review the worktree and any changes before removing an individual checkout with Git. Do not remove worktrees containing changes you want to keep. Logs are session-only.

## Build from source

In a Visual Studio Developer PowerShell with the C++ Windows desktop workload and CMake installed:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix staging
```

CMake pulls a pinned Dear ImGui revision; pass `-DBRANCHDECK_IMGUI_DIR=<checkout>` to use that revision offline. The portable core tests also build on Linux. On GitHub, the workflow builds and tests pushes to `main` and pull requests. A pushed `v*` tag also publishes the Windows ZIP and SHA-256 checksum once the build succeeds.

See the [Git worktree docs](https://git-scm.com/docs/git-worktree) for removing checkouts and [Dear ImGui](https://github.com/ocornut/imgui) for the UI and backend license.
