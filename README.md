# Z Code

Z Code is a desktop development environment with a code editor, terminal tabs, a system monitor, an API tester, and utility panels. The application source and build scripts are in `Z-Workspace/`.

Copyright (C) 2026 Nur Mohammad Srizon. All rights reserved. Z Code's original code and branding are proprietary; third-party components remain under their own licenses. See [`LICENSE.txt`](Z-Workspace/LICENSE.txt) and [`THIRD_PARTY_NOTICES.txt`](Z-Workspace/THIRD_PARTY_NOTICES.txt).

## Run a Linux development build

On Debian or Ubuntu, install the build dependencies:

```bash
sudo apt update
sudo apt install build-essential cmake qt6-base-dev qt6-base-dev-tools libqt6opengl6-dev libgl1-mesa-dev
```

From the repository root, configure, compile, and launch:

```bash
cmake -S Z-Workspace -B Z-Workspace/build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build Z-Workspace/build-linux --parallel 2
./Z-Workspace/build-linux/zcode
```

## Build a Debian installer

Install `dpkg-dev`, build the program, and package it:

```bash
sudo apt install dpkg-dev
cmake -S Z-Workspace -B Z-Workspace/build-linux-ci -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build Z-Workspace/build-linux-ci --parallel 2
cpack --config Z-Workspace/build-linux-ci/CPackConfig.cmake -G DEB
```

The `.deb` is written to `Z-Workspace/dist/` with its version and architecture in the name. Install it with:

```bash
sudo apt install ./Z-Workspace/dist/z-code_*.deb
```

## Build a Windows x64 installer

Use Windows 10/11 x64 with Visual Studio 2022 (Desktop development with C++ and Windows SDK), CMake, Qt 6 MSVC 2022 64-bit, and NSIS 3. The Qt kit must include `bin\windeployqt.exe`.

Open PowerShell at the repository root and pass your Qt kit folder:

```powershell
.\Z-Workspace\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64"
```

The installer is created under `Z-Workspace\dist\` as `z-code-<version>-win64.exe`. The package includes the Qt deployment, MSVC runtime DLLs, application icon, and license screen. Run it and use the Z Code shortcut to launch the app.

For a development build with debug symbols and a separate development shortcut, run:

```powershell
.\Z-Workspace\build-windows-dev.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64"
```

## Build installers in GitHub Actions

`.github/workflows/windows-installer.yml` builds both the Windows x64 NSIS installer and Debian `.deb` when app files or the workflow are pushed to `main`. It can also be started from **Actions → Build Z Code Production Installers → Run workflow**. Download `z-code-windows-x64-installer` and `z-code-debian-installer` from that run's artifacts.

## Editor shortcuts

| Shortcut | Action |
| --- | --- |
| Ctrl+Shift+O | Open a project folder |
| Ctrl+S | Save the current file |
| Ctrl+F, F3, Shift+F3 | Find, next match, previous match |
| Ctrl+G | Go to line |
| Ctrl+Space, F12, F2, Alt+Shift+F | Suggest, go to definition, rename, format |
| Ctrl+, | Open Settings (reset buttons are at the bottom of that page) |

Settings can be reset per section or all at once. Resetting never touches projects, files or API request history.

## Product details

- Product: Z Code
- Main developer and copyright holder: Nur Mohammad Srizon
- License for original Z Code materials: Proprietary, all rights reserved
- Package version: see `project(...)` in `Z-Workspace/CMakeLists.txt`

