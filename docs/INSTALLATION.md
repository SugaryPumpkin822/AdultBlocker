# Installation
Requirements: 64-bit Windows 10 or 11, and the Visual C++ 2015-2022 runtime.
Building also needs Visual Studio 2022 with C++, CMake 3.25+ and Git.

- From source: run `install.bat`. From a package made by `tools\package.bat`: unzip and run `install.bat`; no compiler needed.
- Remove: `uninstall.bat`. Rules and logs remain in `%ProgramData%\PornBlock`.
- Upgrade: run the new `install.bat`.
- CUDA (optional): configure with `-DPORNBLOCK_CUDA=ON`, install CUDA 12 and cuDNN 9, then `PornBlock set gpu on`.
  CPU is recommended: the model takes microseconds, so a GPU adds cost without benefit.
