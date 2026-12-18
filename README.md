# Z Workspace

Build, package, and install instructions for Z Workspace. Run commands from this folder, which contains `CMakeLists.txt` and `build-windows.ps1`.

## What builds are provided

| Host platform | Shell used by the app | Installer/package output |
| --- | --- | --- |
| Linux | Bash | Debian `.deb` and `.tar.gz` |
| Windows 10/11 x64 | PowerShell (`pwsh` first, then Windows PowerShell) | NSIS `.exe` installer |

Build each installer on its target operating system. The Windows NSIS installer is not cross-compiled by the Linux build.

## Requirements

### Linux

- CMake 3.16 or newer
- C++17 compiler and standard build tools
- Qt 6 development files with Core, Gui, Widgets, and Network (Qt 5 can compile the app, but Qt 6 is recommended for deployment)
- `dpkg-dev` for building the Debian package
- Bash

On Debian or Ubuntu, install the common build dependencies with:

```bash
sudo apt update
sudo apt install build-essential cmake qt6-base-dev qt6-base-dev-tools dpkg-dev bash
```

### Windows

- Windows 10/11, 64-bit
- Visual Studio 2022 with the **Desktop development with C++** workload and Windows SDK
- CMake 3.16 or newer
- Qt 6 MSVC 2022 64-bit with Core, Gui, Widgets, and Network; its `bin` directory must contain `windeployqt.exe`
- NSIS 3 with `makensis.exe` available on `PATH`
- PowerShell

The `QtDir` argument is the Qt kit directory, not its `bin` directory. For example: `C:\Qt\6.8.3\msvc2022_64`.

## Build and run on Linux

Configure a Release build:

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
```

Compile it:

```bash
cmake --build build-release --config Release --parallel
```

Run the built app:

```bash
./build-release/zworkspace
```

`cmake -S` reads the project and creates build files. `cmake --build` compiles the app; `--config Release` selects the optimized configuration where the generator uses configurations. `--parallel` lets CMake choose parallel compilation.

### Install the Linux build directly

To install just for your user:

```bash
cmake --install build-release --prefix "$HOME/.local"
```

Run it with:

```bash
"$HOME/.local/bin/zworkspace"
```

To install system-wide instead, use:

```bash
sudo cmake --install build-release --prefix /usr/local
```

The install rules also install the desktop launcher and app icons on Linux.

## Create Linux installation files

CPack uses the install rules in `CMakeLists.txt` to stage the app and produce packages. Create the Debian package:

```bash
cpack --config build-release/CPackConfig.cmake -G DEB
```

Create the compressed tarball:

```bash
cpack --config build-release/CPackConfig.cmake -G TGZ
```

Run these as separate commands. Both outputs go into `dist/`; filenames include the package version from `CMakeLists.txt` (currently `2.079`). The Debian package records shared-library dependencies for the package manager.

Install or upgrade the Debian package:

```bash
sudo apt install ./dist/z-workspace-2.079-Linux.deb
```

Remove it later with:

```bash
sudo apt remove z-workspace
```

The tarball is an archive of the install tree. Extract and run it without installing system-wide:

```bash
mkdir -p "$HOME/.local/opt/z-workspace"
tar -xzf dist/z-workspace-2.079-Linux.tar.gz -C "$HOME/.local/opt/z-workspace"
"$HOME/.local/opt/z-workspace/z-workspace-2.079-Linux/bin/zworkspace"
```

If the project version changes, substitute the new versioned filenames. The tarball still needs compatible Qt runtime libraries installed on the machine.

## Build and package on Windows

The included PowerShell script configures a Visual Studio 2022 x64 Release build, compiles it, and creates the NSIS installer in `dist/`:

```powershell
.\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64"
```

Use `.\build-windows.ps1` (with no leading slash) from PowerShell. Replace the example Qt version/path with the Qt MSVC kit installed on your machine. If script execution is blocked by the current PowerShell policy, run it for this process only:

```powershell
powershell -ExecutionPolicy Bypass -File .\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64"
```

The script checks that `windeployqt.exe` exists in `QtDir\bin` and that `makensis.exe` is on `PATH`. It then runs the equivalent CMake and CPack steps. List the generated installer with:

```powershell
Get-ChildItem .\dist\*.exe
```

Run the generated `.exe` and follow the installer prompts. The app itself chooses PowerShell at runtime on Windows.

### Manual Windows build and installer commands

These are the steps performed by `build-windows.ps1`, shown separately:

```powershell
$QtDir = "C:\Qt\6.8.3\msvc2022_64"
$env:PATH = "$QtDir\bin;$env:PATH"
cmake -S . -B build-windows -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$QtDir" -DCMAKE_BUILD_TYPE=Release
cmake --build build-windows --config Release
cpack --config build-windows\CPackConfig.cmake -C Release -G NSIS
```

`-G "Visual Studio 17 2022" -A x64` selects the Visual Studio 2022 64-bit toolchain. `CMAKE_PREFIX_PATH` tells CMake where the Qt kit is. CPack runs the install rules and NSIS to make the installer. The installer is written to `dist/`.

To run the Windows build without installing it:

```powershell
.\build-windows\Release\zworkspace.exe
```

## Rebuild after changing source

Re-run the configure command for the relevant platform, then `cmake --build`. CMake updates existing build files when configuration changes. Re-run the matching CPack command to refresh installation files. The app and package version is set on the `project(...)` line in `CMakeLists.txt`.

## Troubleshooting

- **CMake cannot find Qt:** install the Qt development kit and pass its root using `-DCMAKE_PREFIX_PATH=...` (Windows), or install `qt6-base-dev` (Debian/Ubuntu).
- **Debian package creation cannot find `dpkg-shlibdeps`:** install `dpkg-dev` and rerun the DEB CPack command.
- **Windows script says `windeployqt.exe` is missing:** pass the Qt MSVC kit root as `-QtDir`, such as `C:\Qt\6.8.3\msvc2022_64`, and confirm that `bin\windeployqt.exe` exists there.
- **Windows script says NSIS is missing:** install NSIS 3 and add the directory containing `makensis.exe` to `PATH`, then reopen PowerShell.
- **A package filename is different:** check the CMake project version and list files in `dist/`; CPack includes version and platform in its generated names.
- **The Linux tarball does not start on another machine:** install compatible Qt runtime libraries, or use the Debian package on Debian/Ubuntu so its dependencies are installed automatically.
