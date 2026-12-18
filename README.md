# Z Workspace

Z Workspace is a desktop development workspace with a code editor, terminal tabs, a system monitor, and utility panels. The C++ source and build scripts live in `Z-Workspace/`.

## Build from the repository root

Open a terminal in the folder containing this README and `Z-Workspace`. All commands below use paths relative to that folder.

### Linux

Install the build dependencies on Debian or Ubuntu

```bash
sudo apt update
sudo apt install build-essential cmake qt6-base-dev qt6-base-dev-tools dpkg-dev bash
```

Configure, compile, and run

```bash
cmake -S Z-Workspace -B Z-Workspace/build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build Z-Workspace/build-linux --config Release --parallel 2
./Z-Workspace/build-linux/zworkspace
```

CMake uses the Qt Widgets and Network development libraries. The build uses two parallel jobs to limit memory use. Increase the number if your machine has enough RAM.

### Linux packages

After building, create the Debian installer and tarball

```bash
cpack --config Z-Workspace/build-linux/CPackConfig.cmake -G DEB
cpack --config Z-Workspace/build-linux/CPackConfig.cmake -G TGZ
```

The files appear in `Z-Workspace/dist/`. For version 2.079, install the Debian package with

```bash
sudo apt install ./Z-Workspace/dist/z-workspace-2.079-Linux.deb
```

Remove the installed package with

```bash
sudo apt remove z-workspace
```

To run from the tarball without a system installation

```bash
mkdir -p "$HOME/.local/opt/z-workspace"
tar -xzf Z-Workspace/dist/z-workspace-2.079-Linux.tar.gz -C "$HOME/.local/opt/z-workspace"
"$HOME/.local/opt/z-workspace/z-workspace-2.079-Linux/bin/zworkspace"
```

The tarball requires compatible Qt runtime libraries on the host. Substitute the version in `CMakeLists.txt` if it changes.

For a direct per-user install from the build tree

```bash
cmake --install Z-Workspace/build-linux --prefix "$HOME/.local"
"$HOME/.local/bin/zworkspace"
```

## Windows build and installer

Use Windows 10 or 11 x64 with the following installed

- Visual Studio 2022 with **Desktop development with C++** and the Windows SDK
- CMake 3.16 or newer, with `cmake` and `cpack` on `PATH`
- CMake 3.16 or newer, or the version required by your Qt kit
- Qt 6 MSVC 2022 64-bit, including Widgets, Network, and `bin\windeployqt.exe`
- NSIS 3, with `makensis.exe` on `PATH`
- PowerShell

From PowerShell in the repository root, run the provided script. Replace the example Qt path with your installed MSVC kit directory.

```powershell
.\Z-Workspace\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64"
```

The script configures a Visual Studio x64 build, compiles Release, and creates the NSIS installer in `Z-Workspace\dist\`. List the installer with

```powershell
Get-ChildItem .\Z-Workspace\dist\*.exe
```

Run the generated installer and follow its prompts. If PowerShell blocks script execution, the following applies the policy override to this invocation only.

```powershell
powershell -ExecutionPolicy Bypass -File .\Z-Workspace\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64"
```

### Manual Windows commands

To perform the same steps individually, open PowerShell in the repository root and set the Qt kit path

```powershell
$QtDir = "C:\Qt\6.8.3\msvc2022_64"
$env:PATH = "$QtDir\bin;$env:PATH"
cmake -S Z-Workspace -B Z-Workspace\build-windows -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$QtDir"
cmake --build Z-Workspace\build-windows --config Release
cpack --config Z-Workspace\build-windows\CPackConfig.cmake -C Release -G NSIS
```

To run the compiled program from the build tree in this PowerShell session

```powershell
.\Z-Workspace\build-windows\Release\zworkspace.exe
```

Build the Windows installer on Windows. The Linux commands produce Linux packages.

## Troubleshooting

- If CMake cannot find `CMakeLists.txt`, run the commands from the repository root and check that `Z-Workspace/CMakeLists.txt` exists.
- If CMake reports that a cache was created in another directory, use a fresh build directory. The copied `build` and `build-release` directories can contain paths from the original machine. The Windows script uses `Z-Workspace\build-windows`, so rename that folder first if it contains a stale cache.
- If Qt is missing, install the Qt development kit. On Windows, pass the MSVC kit root to `-QtDir`, with `bin\windeployqt.exe` underneath it.
- If DEB packaging cannot find `dpkg-shlibdeps`, install `dpkg-dev`.
- If the Windows script cannot find NSIS, add the folder containing `makensis.exe` to `PATH` and reopen PowerShell.
- Package names include the project version. Check `Z-Workspace/dist/` for the generated filename.

## Rebuild

Run the build command again after editing source files, then rerun the relevant CPack command to refresh the installer. The package version comes from `project(...)` in `Z-Workspace/CMakeLists.txt`.

