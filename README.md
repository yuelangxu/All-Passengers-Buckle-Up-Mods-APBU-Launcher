# All Passengers Buckle Up Mods — APBU Launcher

A native Windows x64 launcher and cabin designer for ALL PASSENGERS BUCKLE UP Demo. This independent mod targets Steam build 27809580. The native modules check the game build before loading.

## Build 1.2.8

Release an added trolley near an empty added dock on the same aircraft. Once the trolley brakes, it slides into position and plays the game's docking click for the host and nearby players. Stock trolley interactions remain available.

Use Windows x64, PowerShell 7, Visual Studio 2022 C++ x64 build tools, the Windows SDK and 64-bit CPython 3.11 with the Python launcher. From the repository root run

~~~powershell
pwsh -NoProfile -File ./build.ps1 -Package
~~~

The local installer is written to `APBU-ModLauncher/build/APBU-Setup.msi`. For a development build omit `-Package`. Start the offline designer with

~~~powershell
./APBU-ModLauncher/build/APBUModLauncher.exe --designer
~~~

The build runs the native tests. For launcher integration tests set `APBU_LAUNCHER_TEST_GAME` to the supported shipping executable before building. No game installation, saved game, cabin layout or local user profile is included. Test in a private room and keep backups of custom layouts.

## Use

- Design a cabin in 2D or 3D. Select the fixed cabinet and choose **Config Locker**. Enable **Auto stack** for microwaves, coffee makers, bins and toilets. Each trolley dock gets an interactive trolley.
- Choose Vanilla, Tab Lite, Classic single-plane or Full Chaos twin-plane play.
- Press **Tab** as host to adjust Pilot, Co-pilot and Other Seats. All three start at 0.50. Extra cockpit seats stay in Other Seats. A personal weight of 0.50 follows the current seat.
- Classic hosts can switch blade element flight physics and local flight warnings independently during play. Both default to off. The model takes effect in the air. The solver is for gameplay only.

## 中文简明说明

项目适配 Windows x64 游戏演示版构建 27809580。运行上面的构建命令可生成本机安装包。房主按 Tab 打开设置，经典单机版可独立切换真实空气动力学和飞行语音警告。原装正副驾驶以外的新增座椅统一使用「其他座椅」权重。选中工具柜后，在左下角配置库存。打开自动堆叠后可在已有小物件上继续放置，按 Esc 退出。

## Components

The launcher and installer are in APBU-ModLauncher. APBU-TabLite supplies the roster, shared layouts and interaction scripts. APBU-ClassicSeatsMod implements single-plane host behavior. APBU-AirbusChaosMod contains twin-plane behavior and the flight solver and warning mixer. The aerodynamics directory contains two selected section tables for NACA 0012 and SC(2)-0714 and dynamic stall support. The tables are numerical model outputs.

## License and third-party files

Copyright 2027 APBU contributors. The project source is licensed under the GNU General Public License version 3 only (GPL-3.0-only). See [LICENSE](LICENSE).

This private distribution contains a single build input, APBU-AirbusChaosMod/APBU-Dependencies.bundle. The build verifies its SHA-256 and embeds the active warning clips as Win32 resources in both flight DLLs. The installer contains the required runtime and deploys it locally. Keep the MIT notice in ue4ss/LICENSE inside the archived UE4SS distribution. Warning recordings are excluded from the source license. Confirm redistribution permission before sharing them or any installer containing them outside this private repository. No affiliation with the game developer is implied.
