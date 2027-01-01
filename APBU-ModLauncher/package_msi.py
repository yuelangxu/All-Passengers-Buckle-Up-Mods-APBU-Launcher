"""Build the per-user Windows Installer package using CPython 3.11 x64."""
from pathlib import Path
import ctypes as ct
import hashlib
import json
import os
import re
import tempfile
import uuid
import warnings

with warnings.catch_warnings():
    warnings.simplefilter("ignore", DeprecationWarning)
    import msilib as m
    from msilib import schema, sequence, text

ROOT = Path(__file__).resolve().parent
BUILD = ROOT / "build"
PAYLOAD = BUILD / "msi-payload"
WORK = ROOT / "work" / "msi-compiler"
OUTPUT = BUILD / "APBU-Setup.msi"
NAME = "APBU Mod Launcher"
TITLE = NAME + " Setup"
UPGRADE = "{5D4037B8-84C5-4AD3-82CA-11C54F125C7F}"
VERSION = "1.2.7"
REGKEY = r"Software\APBU\Launcher\Installer"
MAIN = "APBUModLauncher.exe"
SETUP = "APBU-GameSetup.exe"


def stable_guid(name):
    return "{" + str(uuid.uuid5(uuid.UUID(UPGRADE), name.casefold())).upper() + "}"


PRODUCT = stable_guid("product:" + VERSION)


def file_hash(path):
    # Use the Windows Installer API to populate MsiFileHash for unversioned files.
    data = (ct.c_int32 * 5)()
    data[0] = ct.sizeof(data)
    error = ct.windll.msi.MsiGetFileHashW(str(path), 0, ct.byref(data))
    if error:
        raise ct.WinError(error)
    return tuple(data[1:])


def file_names(relative):
    # The staged file names are ASCII. User-selected directories are Unicode at runtime.
    path = relative.as_posix()
    key = uuid.uuid5(uuid.UUID(UPGRADE), "key:" + path.casefold()).hex.upper()
    ext = re.sub("[^A-Z0-9]", "", relative.suffix.upper())[:3]
    short = "A" + key[:7] + ("." + ext if ext else "")
    return key, short + "|" + relative.name



def embed_cabinet(db, cabinet):
    # The system cabinet tool supports a larger LZX compression window than FCI's default.
    # Keep cabinet members in the exact order of the MSI File.Sequence column.
    import subprocess
    directive = WORK / "payload.ddf"
    lines = [
        ".OPTION EXPLICIT", ".Set CabinetNameTemplate=APBU.cab", ".Set DiskDirectoryTemplate=.",
        ".Set Cabinet=on", ".Set Compress=on", ".Set CompressionType=LZX",
        ".Set CompressionMemory=21", ".Set MaxDiskSize=0", ".Set MaxCabinetSize=0",
        ".Set FolderSizeThreshold=0", ".Set RptFileName=payload.rpt", ".Set InfFileName=payload.inf",
    ]
    for filename, file_id in cabinet.files:
        local = os.path.relpath(filename, WORK)
        lines.append(f'"{local}" {file_id}')
    directive.write_text("\n".join(lines) + "\n", encoding="ascii")
    tool = Path(os.environ["SystemRoot"]) / "System32" / "makecab.exe"
    env = os.environ.copy()
    env.update(TEMP=str(WORK), TMP=str(WORK))
    p = subprocess.run([str(tool), "/V1", "/F", directive.name], cwd=WORK, env=env, capture_output=True, timeout=120)
    if p.returncode:
        raise RuntimeError((p.stdout + p.stderr).decode("mbcs", "replace")[-1000:])
    archive = WORK / "APBU.cab"
    if not archive.is_file():
        raise FileNotFoundError(archive)
    m.add_data(db, "Media", [(1, cabinet.index, None, "#" + cabinet.name, None, None)])
    m.add_stream(db, cabinet.name, str(archive))
    db.Commit()

def version_of(path):
    # Windows Installer compares the fixed file version, even when the string
    # resource is missing. Omitting it can skip a DLL during a major upgrade.
    if path.suffix.lower() not in (".exe",".dll"):
        return None
    value = ct.create_unicode_buffer(128)
    size = ct.c_ulong(len(value))
    result = ct.windll.msi.MsiGetFileVersionW(str(path), value, ct.byref(size), None, None)
    if result == 1006:
        return None
    if result or not re.fullmatch(r"\d+\.\d+\.\d+\.\d+",value.value):
        raise OSError(result, "Cannot read binary version", str(path))
    return value.value


def add_payload(db, files):
    add = lambda table, rows: m.add_data(db, table, rows)
    add("Directory", [
        ("TARGETDIR", None, "SourceDir"),
        ("LocalAppDataFolder", "TARGETDIR", "."),
        ("Programs", "LocalAppDataFolder", "Programs"),
        ("INSTALLFOLDER", "Programs", "APBUMOD|APBU Mod Launcher"),
        ("DesktopFolder", "TARGETDIR", "."),
        ("ProgramMenuFolder", "TARGETDIR", "."),
        ("LauncherMenu", "ProgramMenuFolder", "APBU"),
    ])
    add("Feature", [("Launcher", None, NAME, "Launcher, mods and game setup", 1, 1, "INSTALLFOLDER", 0)])
    dirs = {Path("."): "INSTALLFOLDER"}
    for path in files:
        for sub in reversed(path.parents):
            if sub not in dirs:
                key, name = file_names(sub)
                dirs[sub] = "D" + key
                add("Directory", [(dirs[sub], dirs[sub.parent], name)])

    def component(identifier, location, key_path, condition=None, registry=False):
        flags = 256 | (4 if registry else 0)
        add("Component", [(identifier, stable_guid(identifier), location, flags, condition, key_path)])
        add("FeatureComponents", [("Launcher", identifier)])

    cab = m.CAB("APBU.cab")
    for rel in files:
        path = PAYLOAD / rel
        key, name = file_names(rel)
        file_id = {MAIN: "LauncherExe", SETUP: "SetupExe"}.get(rel.as_posix(), "F" + key)
        component_id = "C" + key
        seq, _ = cab.append(str(path), rel.name, file_id)
        component(component_id, dirs[rel.parent], file_id)
        version = version_of(path)
        add("File", [(file_id, component_id, name, path.stat().st_size, version, None, 512, seq)])
        if not version:
            add("MsiFileHash", [(file_id, 0, *file_hash(path))])

    component("MenuLinks", "LauncherMenu", "InstallPath", registry=True)
    component("DesktopLink", "DesktopFolder", "DesktopMarker", 'DESKTOPSHORTCUT = "1"', True)
    add("Registry", [
        ("InstallPath", 1, REGKEY, "InstallFolder", "[INSTALLFOLDER]", "MenuLinks"),
        ("DesktopMarker", 1, REGKEY, "DesktopShortcut", "#1", "DesktopLink"),
    ])
    add("RegLocator", [("PriorFolder", 1, REGKEY, "InstallFolder", 18)])
    add("AppSearch", [("INSTALLFOLDER", "PriorFolder")])
    add("Shortcut", [
        ("LaunchMenu", "LauncherMenu", "APBU|APBU Mod Launcher", "MenuLinks",
         "[#LauncherExe]", None, NAME, None, None, None, 1, "INSTALLFOLDER"),
        ("LaunchDesktop", "DesktopFolder", "APBUMSI|APBU Mod Launcher (MSI)", "DesktopLink",
         "[#LauncherExe]", None, NAME, None, None, None, 1, "INSTALLFOLDER"),
    ])
    # Only remove the empty Start menu folder. No wildcard deletion in user folders.
    add("RemoveFile", [("EmptyMenu", "MenuLinks", None, "LauncherMenu", 2)])
    embed_cabinet(db, cab)


def add_dialogs(db):
    add = lambda table, rows: m.add_data(db, table, rows)
    add("TextStyle", [
        ("Body", "Segoe UI", 9, 0x302419, 0),
        ("Heading", "Segoe UI", 14, 0x302419, 1),
        ("Accent", "Segoe UI", 9, 0xC96101, 1),
        ("Label", "Segoe UI", 9, 0x302419, 1),
        ("Hint", "Segoe UI", 9, 0x6D5D52, 0),
    ])
    add("CheckBox", [("DESKTOPSHORTCUT", "1"), ("OPENLAUNCHER", "1")])
    # Only the interactive Finish button can launch the installed application.
    add("CustomAction", [("OpenLauncher", 18 | 64 | 128, "LauncherExe", None)])

    def page(name, title, subtitle, first, default, cancel, modal=True):
        dlg = m.Dialog(db, name, 50, 50, 390, 252, 3 if modal else 1, TITLE, first, default, cancel)
        dlg.text("Heading", 18, 12, 354, 22, 3, "{\\Heading}" + title)
        dlg.text("Intro", 19, 37, 352, 23, 3, subtitle)
        dlg.line("Divider", 0, 211, 390, 1)
        return dlg

    dlg = page("InstallDlg", "Choose an installation folder",
               "Install the launcher, game setup and mods for your Windows account.",
               "Folder", "Install", "Cancel")
    dlg.text("FolderLabel", 19, 64, 345, 13, 3, "{\\Label}Install to")
    dlg.control("Folder", "PathEdit", 19, 81, 271, 19, 11, "_BrowseProperty", None,
                "Browse", "Choose a writable folder|")
    browse = dlg.pushbutton("Browse", 296, 80, 75, 21, 3, "&Browse...", "Shortcut")
    browse.event("SpawnDialog", "BrowseDlg")
    dlg.checkbox("Shortcut", 19, 110, 345, 16, 3, "DESKTOPSHORTCUT",
                 "Create a &desktop shortcut", "Install")
    dlg.text("SteamLabel", 19, 145, 352, 14, 3, "{\\Accent}Steam game folder")
    dlg.text("SteamDetails", 19, 164, 353, 38, 3,
             "The launcher finds your Steam game and configures the required files when you first open it. "
             "Choose Game setup in the launcher to change the game location.")
    install = dlg.pushbutton("Install", 213, 221, 76, 21, 3, "&Install", "Cancel")
    install.event("SetTargetPath", "[_BrowseProperty]", "1", 1)
    install.event("[DESKTOPSHORTCUT]", "0", "NOT DESKTOPSHORTCUT", 2)
    install.event("[FreshInstall]", "1", "1", 3)
    install.event("EndDialog", "Return", "1", 4)
    dlg.pushbutton("Cancel", 296, 221, 75, 21, 3, "Cancel", "Folder").event("EndDialog", "Exit")

    dlg = m.Dialog(db, "BrowseDlg", 50, 50, 355, 266, 3, "Select installation folder", "Drives", "Use", "Cancel")
    dlg.text("ChooseLabel", 15, 12, 325, 16, 3, "{\\Label}Choose a drive and folder")
    dlg.control("Drives", "DirectoryCombo", 15, 33, 195, 90, 11 | 0x70000, "_BrowseProperty",
                None, "Up", None)
    dlg.pushbutton("Up", 216, 32, 42, 19, 3, "&Up", "New").event("DirectoryListUp", "0")
    dlg.pushbutton("New", 263, 32, 77, 19, 3, "&New folder", "Folders").event("DirectoryListNew", "0")
    dlg.control("Folders", "DirectoryList", 15, 58, 325, 123, 11, "_BrowseProperty", None, "Path", None)
    dlg.control("Path", "PathEdit", 15, 190, 325, 19, 11, "_BrowseProperty", None, "Use", None)
    dlg.line("Divider", 0, 221, 355, 1)
    use = dlg.pushbutton("Use", 159, 232, 100, 21, 3, "&Choose folder", "Cancel")
    use.event("SetTargetPath", "[_BrowseProperty]", "1", 1)
    use.event("EndDialog", "Return", "1", 2)
    cancel = dlg.pushbutton("Cancel", 265, 232, 75, 21, 3, "Cancel", "Drives")
    cancel.event("Reset", "0", "1", 1)
    cancel.event("EndDialog", "Return", "1", 2)

    dlg = page("MaintenanceDlg", "Manage APBU Mod Launcher",
               "Repair the installed files or remove this application from your account.",
               "Repair", "Repair", "Cancel")
    dlg.text("Location", 19, 67, 350, 32, 3, "{\\Hint}[INSTALLFOLDER]")
    dlg.text("Notes", 19, 111, 352, 62, 3,
             "Uninstalling removes the launcher, setup tools and their packaged files. "
             "Mods and settings already deployed into the game folder stay in place. "
             "To turn mods off, select Vanilla in the launcher before uninstalling.")
    repair = dlg.pushbutton("Repair", 130, 221, 76, 21, 3, "&Repair", "Remove")
    repair.event("[REINSTALLMODE]", "amus", "1", 1)
    repair.event("[REINSTALL]", "ALL", "1", 2)
    repair.event("EndDialog", "Return", "1", 3)
    remove = dlg.pushbutton("Remove", 213, 221, 76, 21, 3, "&Remove", "Cancel")
    remove.event("[REMOVE]", "ALL", "1", 1)
    remove.event("EndDialog", "Return", "1", 2)
    dlg.pushbutton("Cancel", 296, 221, 75, 21, 3, "Cancel", "Repair").event("EndDialog", "Exit")

    dlg = page("ProgressDlg", "APBU Mod Launcher", "Windows Installer is applying your changes.",
               "Cancel", "Cancel", "Cancel", False)
    dlg.control("Progress", "ProgressBar", 19, 105, 352, 12, 3, None, "0", None, None).mapping("SetProgress", "Progress")
    dlg.text("Action", 19, 127, 352, 50, 3, "").mapping("ActionText", "Text")
    dlg.pushbutton("Cancel", 296, 221, 75, 21, 3, "Cancel", "Cancel").event("EndDialog", "Exit")

    dlg = page("FinishDlg", "Setup complete",
               "Windows Installer has finished applying your changes.", "Finish", "Finish", "Finish")
    ready = dlg.text("Ready", 19, 70, 352, 45, 3,
             "Open APBU Mod Launcher from the Start menu to play or design a cabin offline. "
             "Choose Game setup in the launcher to connect a different game folder.")
    ready.condition("Hide", "NOT FreshInstall")
    launch = dlg.checkbox("Launch", 19, 151, 335, 18, 3, "OPENLAUNCHER", "Open APBU Mod &Launcher", "Finish")
    launch.condition("Hide", "NOT FreshInstall")
    end = dlg.pushbutton("Finish", 296, 221, 75, 21, 3, "&Finish", "Launch")
    end.event("DoAction", "OpenLauncher", 'OPENLAUNCHER = "1" AND FreshInstall AND NOT REMOVE', 1)
    end.event("EndDialog", "Return", "1", 2)

    for name, title, detail in [
        ("FatalError", "Setup could not finish", "Check your chosen folder and available disk space, then try again."),
        ("UserExit", "Setup canceled", "Windows Installer stopped at your request."),
    ]:
        dlg = page(name, title, detail, "Close", "Close", "Close")
        dlg.pushbutton("Close", 296, 221, 75, 21, 3, "&Close", "Close").event("EndDialog", "Return")

def add_sequences(db):
    add = lambda table, rows: m.add_data(db, table, rows)
    add("Property", [
        ("UpgradeCode", UPGRADE), ("REINSTALLMODE", "amus"), ("INSTALLLEVEL", "1"), ("DefaultUIFont", "Body"),
        ("ARPNOMODIFY", "1"),
        ("_BrowseProperty", "INSTALLFOLDER"), ("DESKTOPSHORTCUT", "1"), ("OPENLAUNCHER", "1"),
        ("SecureCustomProperties", "INSTALLFOLDER;DESKTOPSHORTCUT;PREVIOUSAPBU;NEWERAPBU"),
    ])
    add("Upgrade", [
        (UPGRADE, None, VERSION, None, 1, None, "PREVIOUSAPBU"),
        (UPGRADE, VERSION, None, None, 2, None, "NEWERAPBU"),
    ])
    add("LaunchCondition", [
        ("Installed OR VersionNT64 >= 602", "APBU requires 64-bit Windows 8 or later."),
        ("Installed OR NOT NEWERAPBU", "A newer version of APBU is already installed."),
    ])
    # CheckBox treats any defined property (even "0") as checked.
    # Normalize explicit opt-outs in the UI only; silent installs keep the numeric property.
    add("CustomAction", [
        ("ClearDesktopOptOut", 51, "DESKTOPSHORTCUT", "[EmptyOption]"),
        ("ClearLauncherOptOut", 51, "OPENLAUNCHER", "[EmptyOption]"),
    ])
    add("InstallUISequence", [
        ("FindRelatedProducts", "NOT Installed", 200), ("LaunchConditions", None, 300),
        ("AppSearch", None, 400), ("CostInitialize", None, 800),
        ("FileCost", None, 900), ("CostFinalize", None, 1000),
        ("ClearDesktopOptOut", 'NOT Installed AND DESKTOPSHORTCUT = "0"', 1040),
        ("ClearLauncherOptOut", 'NOT Installed AND OPENLAUNCHER = "0"', 1050),
        ("InstallDlg", "NOT Installed", 1100),
        ("MaintenanceDlg", "Installed AND NOT REMOVE AND NOT REINSTALL", 1120),
        ("ProgressDlg", None, 1240), ("ExecuteAction", None, 1300),
        ("FinishDlg", None, -1), ("FatalError", None, -3), ("UserExit", None, -2),
    ])
    add("CustomAction", [("RecordFolder", 51, "ARPINSTALLLOCATION", "[INSTALLFOLDER]")])
    add("InstallExecuteSequence", [
        ("FindRelatedProducts", "NOT Installed", 200), ("LaunchConditions", None, 300),
        ("AppSearch", None, 400), ("CostInitialize", None, 800), ("FileCost", None, 900),
        ("CostFinalize", None, 1000), ("RecordFolder", "NOT REMOVE", 1010),
        ("InstallValidate", None, 1400), ("InstallInitialize", None, 1500),
        ("RemoveExistingProducts", "PREVIOUSAPBU", 1550), ("ProcessComponents", None, 1600),
        ("UnpublishFeatures", None, 1800), ("RemoveRegistryValues", None, 2600),
        ("RemoveShortcuts", None, 3200), ("RemoveFiles", None, 3500),
        ("RemoveFolders", None, 3600), ("CreateFolders", None, 3700),
        ("InstallFiles", None, 4000), ("CreateShortcuts", None, 4500),
        ("WriteRegistryValues", None, 5000), ("RegisterUser", None, 6000),
        ("RegisterProduct", None, 6100), ("PublishFeatures", None, 6300),
        ("PublishProduct", None, 6400), ("InstallFinalize", None, 6600),
    ])
    add("AdminExecuteSequence", sequence.AdminExecuteSequence)
    add("AdminUISequence", [r for r in sequence.AdminUISequence if r[2] > 0])
    add("AdvtExecuteSequence", sequence.AdvtExecuteSequence)
    m.add_tables(db, text)


def query(db, table, keys):
    col = ", ".join(chr(96) + k + chr(96) for k in keys)
    view = db.OpenView("SELECT " + col + " FROM " + chr(96) + table + chr(96))
    view.Execute(None)
    result = []
    while row := view.Fetch():
        result.append(tuple(row.GetString(i + 1) for i in range(len(keys))))
    view.Close()
    return result


def verify(path, files):
    db = m.OpenDatabase(str(path), m.MSIDBOPEN_READONLY)
    components = dict(query(db, "Component", ["Component", "Directory_"]))
    dirs = {d:(p, name.split("|")[-1]) for d,p,name in query(db, "Directory", ["Directory", "Directory_Parent", "DefaultDir"])}
    found = {}
    for comp, name, size in query(db, "File", ["Component_", "FileName", "FileSize"]):
        directory = components[comp]
        rel = Path(name.split("|")[-1])
        while directory != "INSTALLFOLDER":
            directory, prefix = dirs[directory]
            rel = Path(prefix) / rel
        found[rel] = int(size)
    assert found == {f:(PAYLOAD / f).stat().st_size for f in files}
    assert len(query(db, "Shortcut", ["Shortcut"])) == 2
    hashes = {row[0] for row in query(db, "MsiFileHash", ["File_"])}
    versions = {row[0]: row[1] for row in query(db, "File", ["File", "Version"])}
    assert {k for k, v in versions.items() if not v} == hashes
    for rel in files:
        file_id = {MAIN: "LauncherExe", SETUP: "SetupExe"}.get(rel.as_posix(), "F" + file_names(rel)[0])
        assert versions[file_id] == (version_of(PAYLOAD / rel) or "")
    assert any(x[0] == "APBU.cab" for x in query(db, "_Streams", ["Name"]))
    for table in ("InstallExecuteSequence", "InstallUISequence"):
        entries = query(db, table, ["Action", "Sequence"])
        assert len({seq for _,seq in entries}) == len(entries)
    ui = query(db, "Control", ["Dialog_", "Control", "Control_Next"])
    controls = {(d,ctrl) for d,ctrl,_ in ui}
    assert all(not nxt or (d,nxt) in controls for d,ctrl,nxt in ui)
    assert db.GetSummaryInformation(0).GetProperty(m.PID_WORDCOUNT) == 10
    return len(controls)


def checked_payload():
    # The staging tree can outlive a build. Never ship an unlisted file or personal settings.
    manifest = json.loads((BUILD / "manifest.json").read_text(encoding="utf8"))
    expected = {MAIN, SETUP}
    bundle = hashlib.sha256()
    if PAYLOAD.resolve() != PAYLOAD:
        raise ValueError("Invalid MSI staging folder")
    for key, item in manifest.items():
        if key == MAIN:
            continue
        name = item["msiPath"]
        path = PAYLOAD / name
        if (name in expected or not name.isascii() or not name.startswith(("Runtime/", "Mods/"))
                or path.resolve() != path or not path.resolve().is_relative_to(PAYLOAD)):
            raise ValueError("Unexpected staged entry: " + name)
        expected.add(name)
        data = path.read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        if len(data) != item["bytes"] or digest != item["sha256"]:
            raise ValueError("Staged file failed verification: " + name)
        bundle.update((key + digest).encode("ascii"))
    actual = {p.relative_to(PAYLOAD).as_posix() for p in PAYLOAD.rglob("*") if p.is_file()}
    if actual != expected:
        raise ValueError("Unexpected or missing staged files: " + ", ".join(sorted(actual ^ expected)))
    # Both managed executables must contain the version of this exact payload.
    version = bundle.hexdigest().encode("utf-16le")
    for name in (MAIN, SETUP):
        path = PAYLOAD / name
        if path.resolve() != path or version not in path.read_bytes():
            raise ValueError("Rebuild the managed executable for this payload: " + name)
    return [Path(name) for name in sorted(expected, key=str.casefold)]


def build():
    if not m.AMD64:
        raise SystemExit("Use 64-bit CPython 3.11 to build the MSI.")
    files = checked_payload()
    WORK.mkdir(parents=True, exist_ok=True)
    staging = WORK / "package.msi"
    tempfile.tempdir = str(WORK)
    db = m.init_database(str(staging), schema, NAME, PRODUCT, VERSION, "APBU")
    info = db.GetSummaryInformation(8)
    info.SetProperty(m.PID_WORDCOUNT, 10)
    info.SetProperty(m.PID_PAGECOUNT, 500)
    info.SetProperty(m.PID_TEMPLATE, "x64;1033")
    info.SetProperty(m.PID_APPNAME, "APBU MSI packager")
    info.Persist()
    del info
    add_sequences(db)
    add_dialogs(db)
    add_payload(db, files)
    db.Commit()
    del db
    count = verify(staging, files)
    os.replace(staging, OUTPUT)
    print(f"MSI verified: {len(files)} files, 2 shortcuts, {count} controls, {OUTPUT.stat().st_size:,} bytes.")


if __name__ == "__main__":
    build()

