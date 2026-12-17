#!/usr/bin/env python3
"""Caravan build wizard: choose the client's capabilities, then configure and build it.

Run it from anywhere in the repository:

    python3 Port/tools/caravan_wizard.py

It asks which compiler preset to use and which optional capabilities to build
in (Port/cmake/CaravanFeatures.cmake), shows the plan, then runs CMake. Every
question has a command-line flag, so it also runs unattended:

    python3 Port/tools/caravan_wizard.py --preset linux-gcc --enable clientinfo,data-ini --yes
    python3 Port/tools/caravan_wizard.py --recommended --yes

The interactive wizard starts from the recommended set (every capability but
"read data folder first" and DATA.INI, which depend on how the RO folder is
laid out) and shows it as a checklist to change with the arrow keys and Space.
With stdin or stdout not a terminal it uses numbered text prompts instead, so
answers can be piped in.

The capabilities follow the rodecomp-plugins of the same purpose
(https://github.com/rodecomp/rodecomp-plugins); all of them are off in a plain
CMake build, which keeps the client's own behaviour.
"""

from __future__ import annotations

import argparse
import json
import os
import platform
import shlex
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]


@dataclass(frozen=True)
class Capability:
    key: str  # wizard / --enable name
    option: str  # CMake option
    title: str
    summary: str  # one line for the checklist
    description: str
    recommended: bool = True  # ticked by the wizard and --recommended


CAPABILITIES = [
    Capability(
        "clientinfo",
        "CARAVAN_CLIENTINFO",
        "Read clientinfo.xml",
        "server, port and langtype from data\\clientinfo.xml",
        "Reads data\\clientinfo.xml at start-up: the server address and port (--server is then not used), "
        "langtype, GM account lists, loading screens and <readfolder>. The client otherwise uses its built-in "
        "Korean configuration.",
    ),
    Capability(
        "data-folder-first",
        "CARAVAN_READ_DATA_FOLDER_FIRST",
        "Read data folder first",
        "loose files in data\\ win over the GRFs",
        "Reads loose files in the data folder before the GRF archives, so you can change files without repacking "
        "a GRF. clientinfo.xml's <readfolder> turns it on as well when clientinfo.xml is read.",
        recommended=False,
    ),
    Capability(
        "data-ini",
        "CARAVAN_DATA_INI",
        "Multiple GRFs (DATA.INI)",
        "load the GRFs listed in DATA.INI",
        "Loads the GRF archives listed in DATA.INI's [Data] section (0= has the highest priority) instead of "
        "data.grf only. Missing archives are skipped; with no usable entry the client loads data.grf. A DATA.INI "
        "can also be built into the client, so its folder needs none.",
        recommended=False,
    ),
    Capability(
        "translate",
        "CARAVAN_TRANSLATE_TEXT",
        "Translate text to English",
        "the client's built-in Korean texts in English",
        "Shows in English the Korean texts built into the client itself: some window titles and buttons, the "
        "report window, the play-time notice, dates. Texts from the data files (msgstringtable, item names) "
        "come from your data folder.",
    ),
    Capability(
        "custom-paths",
        "CARAVAN_CUSTOM_PATHS",
        "Custom paths",
        "English tables from SystemEN\\ (CustomPaths.toml)",
        "Loads your own files in place of the client's, as named in a CustomPaths.toml (the CustomPaths "
        "plugin's settings) built into the client: e.g. SystemEN\\itemInfo.lua for English item names, "
        "SystemEN\\mapInfo.lub for map names, quest lists, rune tables, clientinfo.xml, licence, login BGM. "
        "Caravan's default points every table at SystemEN.",
    ),
    Capability(
        "service-fixes",
        "CARAVAN_SERVICE_FIXES",
        "Service fixes",
        "Korean ExternalSettings for any langtype",
        "Makes a non-Korean langtype (e.g. 12 in clientinfo.xml) behave like the Korean client, as a "
        "ServiceFixes.toml built into the client says (the ServiceFixes plugin's settings): load "
        "the Korean ExternalSettings (no 'GetTableIntValueForC: attempt to call a nil value' errors when only "
        "service_korea exists), no message-string decoding, service flags always stored.",
    ),
    Capability(
        "skip-eula",
        "CARAVAN_SKIP_EULA",
        "Skip EULA",
        "start at the login window",
        "Starts at the login step without the licence agreement (shown for langtype 12 and a few other "
        "services) or the warning screen (Korea), like the LoginFlow plugin's StartScreen = Skip.",
    ),
    Capability(
        "skip-sso",
        "CARAVAN_SKIP_SSO",
        "Skip SSO login",
        "log in with the typed account and password",
        "Logs in with the account and password typed in the login window (the plain login packet, which "
        "rAthena checks) for every langtype. Korean, Brazilian (12) and French clients otherwise send the "
        "launcher's SSO token, so the login window cannot log in. Like the ClientInfo plugin's AlwaysSendLogin.",
    ),
    Capability(
        "multi-instance",
        "CARAVAN_MULTIPLE_INSTANCES",
        "Allow multiple instances",
        "several clients at once (Windows)",
        "Lets several clients run at the same time. Matters on Windows: the Linux and macOS builds already "
        "allow it.",
    ),
    Capability(
        "window-buttons",
        "CARAVAN_WINDOW_BUTTONS",
        "Window buttons",
        "close and minimize buttons on the game window",
        "Gives the windowed client a close button (it saves and quits as Esc > Exit does) and a minimize "
        "button that works. The client's window has no caption buttons, and it drops minimize in windowed "
        "mode.",
    ),
    Capability(
        "text-code-page",
        "CARAVAN_TEXT_CODE_PAGE",
        "Text code page for every langtype",
        "accents typed in the chat with any langtype",
        "Keeps the client's text in one code page (1252, Western European, by default) whatever the langtype, "
        "like the original client on a Windows with that code page. With the English langtypes the port "
        "otherwise uses the Korean code page, so accents typed in the chat (é ç ã) become '?'. It also "
        "lifts langtype 1's 'English only' refusal of accented chat lines, room titles and names. Langtype 12 "
        "(Brazil) already uses 1252. Not for Korean, Japanese or Chinese servers: their names in the UTF-8 "
        "tables would become '?'.",
    ),
    Capability(
        "font-height",
        "CARAVAN_FONT_HEIGHT",
        "Font height",
        "every client font one cell height (13 px)",
        "Draws every system font the client creates at one cell height, 13 px by default where the client "
        "asks for 12 (CMake: CARAVAN_FONT_HEIGHT_PX). The same as WARP's 'Customize Font Height (Cell)' patch "
        "in a patched Ragexe. The UI keeps its pixel layout, so much larger text clips in fixed boxes.",
        recommended=False,
    ),
]

DEFAULT_TEXT_CODE_PAGE = 1252
DEFAULT_CLIENTINFO_NAME = "clientinfo.xml"

@dataclass(frozen=True)
class BuiltInFile:
    capability: str  # Capability.key it belongs to
    variable: str  # CMake cache variable
    flag: str  # command-line flag
    name: str  # the file as the RO folder has it
    question: str


# Settings files that can be built into the client, so it does not depend on
# the RO folder having them (a missing plugins/ folder silently brought back
# the Korean item names).
BUILT_IN_FILES = [
    BuiltInFile("data-ini", "CARAVAN_DATA_INI_FILE", "--data-ini-file", "DATA.INI",
                "A DATA.INI can be built into the client: its archive list is then used and the client folder "
                "needs no DATA.INI. Empty: the client reads the DATA.INI of its folder."),
    BuiltInFile("custom-paths", "CARAVAN_CUSTOM_PATHS_FILE", "--custom-paths-file", "plugins/CustomPaths.toml",
                "The CustomPaths.toml to build into the client (the RO folder's plugins/ is never read). "
                "Empty: Caravan's default, Port/features/defaults/CustomPaths.toml (SystemEN tables)."),
    BuiltInFile("service-fixes", "CARAVAN_SERVICE_FIXES_FILE", "--service-fixes-file", "plugins/ServiceFixes.toml",
                "The ServiceFixes.toml to build into the client (the RO folder's plugins/ is never read). "
                "Empty: Caravan's default, Port/features/defaults/ServiceFixes.toml (Korean ExternalSettings only)."),
]


PRESETS = {
    "Darwin": ["macos-clang", "macos-clang-x64"],
    "Linux": ["linux-gcc", "linux-clang"],
    "Windows": ["windows-msvc", "windows-clang-cl"],
}


def system_name() -> str:
    name = platform.system()
    return "Windows" if name.startswith(("Windows", "CYGWIN", "MSYS")) else name


def available_presets() -> list[str]:
    """The configure presets of CMakePresets.json that fit this platform."""
    try:
        data = json.loads((REPO / "CMakePresets.json").read_text(encoding="utf-8"))
        names = {preset["name"] for preset in data.get("configurePresets", []) if not preset.get("hidden")}
    except (OSError, ValueError, KeyError):
        names = set()
    wanted = PRESETS.get(system_name(), [])
    # This Mac's own architecture first (the default): an Intel Mac builds
    # x86_64, Apple Silicon arm64. platform.machine() is the process's, and a
    # Python under Rosetta reports x86_64 on Apple Silicon, which then builds
    # what that Python runs as.
    if system_name() == "Darwin" and platform.machine() == "x86_64":
        wanted = list(reversed(wanted))
    return [name for name in wanted if not names or name in names]


# --- interaction -----------------------------------------------------------------------------

class Abort(Exception):
    pass


def _colour_supported() -> bool:
    # NO_COLOR (https://no-color.org) and pipes get plain text.
    if os.environ.get("NO_COLOR") or not sys.stdout.isatty():
        return False
    if system_name() == "Windows":
        os.system("")  # an empty command turns on ANSI escape processing in the Windows console
    return True


COLOUR = _colour_supported()


def style(text: str, *codes: str) -> str:
    """ANSI styling when the terminal takes it: bold, dim, green, yellow, cyan, red."""
    if not COLOUR:
        return text
    table = {"bold": "1", "dim": "2", "red": "31", "green": "32", "yellow": "33", "cyan": "36"}
    return f"\033[{';'.join(table[code] for code in codes)}m{text}\033[0m"


def heading(step: int, total: int, title: str) -> None:
    print()
    print(style(f"[{step}/{total}] {title}", "bold", "cyan"))


def ask(prompt: str, default: str = "") -> str:
    suffix = f" [{default}]" if default else ""
    try:
        answer = input(f"{prompt}{suffix}: ").strip()
    except EOFError:
        raise Abort() from None
    return answer or default


def ask_yes_no(prompt: str, default: bool) -> bool:
    if ARROW_KEYS:
        return ask_yes_no_keys(prompt, default)
    hint = "Y/n" if default else "y/N"
    while True:
        answer = ask(f"{prompt} ({hint})").lower()
        if not answer:
            return default
        if answer in ("y", "yes"):
            return True
        if answer in ("n", "no"):
            return False
        print("  Please answer y or n.")


def ask_choice(prompt: str, choices: list[str], default: str) -> str:
    if ARROW_KEYS:
        return choices[choose_one_keys([MenuItem(choice) for choice in choices], choices.index(default))]
    for index, choice in enumerate(choices, 1):
        marker = " (default)" if choice == default else ""
        print(f"  {index}. {choice}{marker}")
    while True:
        answer = ask(prompt, default)
        if answer in choices:
            return answer
        if answer.isdigit() and 1 <= int(answer) <= len(choices):
            return choices[int(answer) - 1]
        print(f"  Choose 1-{len(choices)} or a name.")


def wrap(text: str, indent: str = "     ", width: int = 88) -> str:
    lines, line = [], ""
    for word in text.split():
        if line and len(indent) + len(line) + 1 + len(word) > width:
            lines.append(indent + line)
            line = word
        else:
            line = f"{line} {word}" if line else word
    if line:
        lines.append(indent + line)
    return "\n".join(lines)


# --- arrow-key menus -------------------------------------------------------------------------
#
# A terminal in cbreak mode (Unix) or msvcrt (Windows) gives single key presses;
# the menu redraws itself in place with ANSI cursor movement. Without a terminal
# on both ends (pipes, scripted answers, TERM=dumb) the numbered text prompts are
# used instead, so the wizard still runs unattended with answers on stdin.

def arrow_keys_available() -> bool:
    if not (sys.stdin.isatty() and sys.stdout.isatty()) or os.environ.get("TERM") == "dumb":
        return False
    if system_name() == "Windows":
        os.system("")  # an empty command turns on ANSI escape processing in the Windows console
        try:
            import msvcrt  # noqa: F401
        except ImportError:  # MSYS / Cygwin Python: no console API, use the text prompts
            return False
        return True
    try:
        import termios  # noqa: F401
        import tty  # noqa: F401
    except ImportError:
        return False
    return True


class KeyReader:
    """Context manager that yields key names: up, down, home, end, space, enter, or the character typed."""

    def __enter__(self) -> "KeyReader":
        self._saved = None
        if system_name() != "Windows":
            import termios
            import tty
            self._fd = sys.stdin.fileno()
            self._saved = termios.tcgetattr(self._fd)
            tty.setcbreak(self._fd)  # keeps ISIG, so Ctrl+C still raises KeyboardInterrupt
        sys.stdout.write("\033[?25l")  # hide the cursor while the menu is shown
        sys.stdout.flush()
        return self

    def __exit__(self, *exc: object) -> None:
        if self._saved is not None:
            import termios
            termios.tcsetattr(self._fd, termios.TCSADRAIN, self._saved)
        sys.stdout.write("\033[?25h")
        sys.stdout.flush()

    def read(self) -> str:
        if system_name() == "Windows":
            import msvcrt
            key = msvcrt.getwch()
            if key == "\x03":
                raise KeyboardInterrupt
            if key in ("\x00", "\xe0"):  # an extended key: its code follows
                return {"H": "up", "P": "down", "G": "home", "O": "end"}.get(msvcrt.getwch(), "")
        else:
            key = self._read_byte()
            if key == "\x1b":
                return self._escape_sequence()
        if key == "\x04":  # Ctrl+D
            raise Abort()
        return {"\r": "enter", "\n": "enter", " ": "space"}.get(key, key)

    def _read_byte(self) -> str:
        data = os.read(self._fd, 1)
        if not data:
            raise Abort()
        return data.decode("latin-1")

    def _escape_sequence(self) -> str:
        import select
        sequence = ""
        # The rest of an escape sequence arrives at once; a lone Esc does not.
        while select.select([self._fd], [], [], 0.05)[0]:
            sequence += self._read_byte()
            if sequence[-1].isalpha() or sequence[-1] == "~":
                break
        return {"[A": "up", "OA": "up", "[B": "down", "OB": "down", "[H": "home", "OH": "home",
                "[1~": "home", "[F": "end", "OF": "end", "[4~": "end"}.get(sequence, "")


@dataclass
class MenuItem:
    label: str
    summary: str = ""
    details: str = ""
    tag: str = ""  # shown after the label, e.g. "*" for recommended


class Menu:
    """An in-place menu: one line per item, the highlighted item's details below."""

    def __init__(self, items: list[MenuItem], help_text: str, footer: str = "") -> None:
        self.items = items
        self.help_text = help_text
        self.footer = footer
        self.cursor = 0
        self.drawn = 0  # lines drawn last time, to move back over them
        self.width = max(40, shutil.get_terminal_size((100, 24)).columns - 1)
        self.label_width = max(len(item.label) for item in items)
        # The details area keeps the height of the longest one, so the menu does not jump.
        self.details_height = max((len(self._details(item)) for item in items), default=0)

    def _details(self, item: MenuItem) -> list[str]:
        return wrap(item.details, indent="    ", width=self.width).splitlines() if item.details else []

    def _fit(self, text: str) -> str:
        # Lines must not wrap, or moving the cursor back over them misses.
        return text if len(text) <= self.width else text[: self.width - 1] + "…"

    def row(self, index: int, marker: str, active: bool, on: bool) -> str:
        item = self.items[index]
        pointer = "›" if active else " "
        label = item.label.ljust(self.label_width)
        tag = f" {item.tag}" if item.tag else "  "
        plain = self._fit(f"  {pointer} {marker} {label}{tag}  {item.summary}")
        if not COLOUR:
            return plain
        # Style the pieces of the fitted line: head (pointer, marker, label), tag, summary.
        head_end = 5 + len(marker) + len(label)
        tag_end = head_end + len(tag)
        head, tag_text, rest = plain[:head_end], plain[head_end:tag_end], plain[tag_end:]
        tag_text = style(tag_text, "yellow") if tag_text.strip() else tag_text
        if active:
            return style(head, "bold", "cyan") + tag_text + style(rest, "cyan")
        if on:
            return style(head, "green", "bold") + tag_text + style(rest, "dim")
        return head + tag_text + style(rest, "dim")

    def draw(self, rows: list[str], final: bool = False) -> None:
        lines = list(rows)
        if not final:
            details = self._details(self.items[self.cursor])
            lines.append("")
            lines += [style(line, "dim") for line in details]
            lines += [""] * (self.details_height - len(details))
            lines.append(style(self._fit("  " + self.help_text), "yellow"))
        out = sys.stdout
        if self.drawn:
            out.write(f"\033[{self.drawn}A\r")
        for line in lines:
            out.write("\033[2K" + line + "\n")
        if final:
            out.write("\033[J")  # the details and help lines of the last draw
        out.flush()
        self.drawn = len(lines)

    def move(self, key: str) -> bool:
        last = len(self.items) - 1
        if key in ("up", "k"):
            self.cursor = last if self.cursor == 0 else self.cursor - 1
        elif key in ("down", "j"):
            self.cursor = 0 if self.cursor == last else self.cursor + 1
        elif key == "home":
            self.cursor = 0
        elif key == "end":
            self.cursor = last
        else:
            return False
        return True


def checklist_keys(items: list[MenuItem], chosen: set[int], presets: dict[str, tuple[str, set[int]]]) -> set[int]:
    """Arrow keys move, Space toggles, a preset letter replaces the set, Enter accepts."""
    letters = "   ".join(f"{letter} {name}" for letter, (name, _) in presets.items())
    menu = Menu(items, f"↑/↓ move   Space toggle   {letters}   Enter continue")
    chosen = set(chosen)
    with KeyReader() as keys:
        while True:
            menu.draw([menu.row(i, "[x]" if i in chosen else "[ ]", i == menu.cursor, i in chosen)
                       for i in range(len(items))])
            key = keys.read()
            if menu.move(key):
                continue
            if key in ("space", "x"):
                chosen ^= {menu.cursor}
            elif key.lower() in presets:
                chosen = set(presets[key.lower()][1])
            elif key == "enter":
                menu.draw([menu.row(i, "[x]" if i in chosen else "[ ]", False, i in chosen)
                           for i in range(len(items))], final=True)
                return chosen


def choose_one_keys(items: list[MenuItem], default: int) -> int:
    """Arrow keys move, Enter picks."""
    menu = Menu(items, "↑/↓ move   Enter choose")
    menu.cursor = default
    with KeyReader() as keys:
        while True:
            menu.draw([menu.row(i, "(•)" if i == menu.cursor else "( )", i == menu.cursor, False)
                       for i in range(len(items))])
            key = keys.read()
            if menu.move(key):
                continue
            if key.isdigit() and 1 <= int(key) <= len(items):
                menu.cursor = int(key) - 1
            elif key == "enter":
                menu.draw([menu.row(i, "(•)" if i == menu.cursor else "( )", False, i == menu.cursor)
                           for i in range(len(items))], final=True)
                return menu.cursor


def ask_yes_no_keys(prompt: str, default: bool) -> bool:
    """One key: y, n, or Enter for the default; the answer is echoed."""
    hint = "Y/n" if default else "y/N"
    sys.stdout.write(f"{prompt} ({hint}) ")
    sys.stdout.flush()
    with KeyReader() as keys:
        while True:
            key = keys.read().lower()
            if key in ("y", "n", "enter"):
                answer = default if key == "enter" else key == "y"
                break
    print("yes" if answer else "no")
    return answer


ARROW_KEYS = arrow_keys_available()


# --- plan ------------------------------------------------------------------------------------

@dataclass
class Plan:
    preset: str
    enabled: list[Capability]
    build_dir: Path
    run_tests: bool
    data_dir: Path | None
    built_in: dict[str, Path] = field(default_factory=dict)  # CMake variable -> file built into the client
    text_code_page: int = DEFAULT_TEXT_CODE_PAGE  # with the text-code-page capability
    clientinfo_name: str = DEFAULT_CLIENTINFO_NAME  # with the clientinfo capability

    def cmake_definitions(self) -> list[str]:
        on = {capability.option for capability in self.enabled}
        definitions = [f"-D{capability.option}={'ON' if capability.option in on else 'OFF'}" for capability in CAPABILITIES]
        # Always passed, so a cached file of an earlier run does not linger.
        for entry in BUILT_IN_FILES:
            definitions.append(f"-D{entry.variable}={self.built_in.get(entry.variable, '')}")
        definitions.append(f"-DCARAVAN_TEXT_CODE_PAGE_NUMBER={self.text_code_page}")
        definitions.append(f"-DCARAVAN_CLIENTINFO_NAME={self.clientinfo_name}")
        return definitions

    def commands(self) -> list[list[str]]:
        cmake = shutil.which("cmake") or "cmake"
        commands = [
            [cmake, "--preset", self.preset, "-B", str(self.build_dir), *self.cmake_definitions()],
            [cmake, "--build", str(self.build_dir), "--target", "caravan"],
        ]
        if self.run_tests:
            commands.append([cmake, "--build", str(self.build_dir)])
            commands.append([shutil.which("ctest") or "ctest", "--test-dir", str(self.build_dir), "--output-on-failure"])
        if system_name() == "Darwin":
            commands.append([cmake, "--build", str(self.build_dir), "--target", "caravan_app"])
        return commands


def parse_capabilities(text: str) -> list[Capability]:
    by_key = {capability.key: capability for capability in CAPABILITIES}
    by_option = {capability.option.lower(): capability for capability in CAPABILITIES}
    result: list[Capability] = []
    for name in filter(None, (part.strip().lower() for part in text.split(","))):
        capability = by_key.get(name) or by_option.get(name)
        if capability is None:
            raise SystemExit(f"unknown capability '{name}'; known: {', '.join(by_key)}")
        if capability not in result:
            result.append(capability)
    return result


def default_build_dir(preset: str) -> Path:
    # A tree of its own, so the plain build of the preset (build/port/<preset>) stays as it is.
    return REPO / "build" / "port" / f"caravan-{preset}"


def recommended_capabilities() -> list[Capability]:
    return [capability for capability in CAPABILITIES if capability.recommended]


def print_checklist(chosen: set[str]) -> None:
    width = max(len(capability.title) for capability in CAPABILITIES)
    for index, capability in enumerate(CAPABILITIES, 1):
        on = capability.key in chosen
        box = style("[x]", "green", "bold") if on else "[ ]"
        title = style(capability.title.ljust(width), "bold") if on else capability.title.ljust(width)
        tag = style(" *", "yellow") if capability.recommended else "  "
        print(f"  {index:>2}. {box} {title}{tag}  {style(capability.summary, 'dim')}")
    print(style(f"  {'':>2}  * recommended", "yellow"))


def choose_capabilities(initial: list[Capability]) -> list[Capability]:
    """A checklist: numbers toggle, letters pick a set, Enter accepts."""
    if ARROW_KEYS:
        items = [MenuItem(capability.title, capability.summary,
                          capability.description + ("  (recommended)" if capability.recommended else ""),
                          "*" if capability.recommended else "")
                 for capability in CAPABILITIES]
        everything = set(range(len(CAPABILITIES)))
        presets = {
            "r": ("recommended", {i for i, capability in enumerate(CAPABILITIES) if capability.recommended}),
            "a": ("all", everything),
            "n": ("none", set()),
        }
        chosen_indices = checklist_keys(items, {CAPABILITIES.index(c) for c in initial}, presets)
        return [capability for index, capability in enumerate(CAPABILITIES) if index in chosen_indices]
    chosen = {capability.key for capability in initial}
    help_line = ('Numbers toggle (e.g. "2 3" or "2-4"); r = recommended, a = all, n = none, '
                 '?N = details of N, ? = all details; Enter = continue.')
    print(wrap(help_line, indent="  "))
    while True:
        print()
        print_checklist(chosen)
        answer = ask("\n  Change", "").strip().lower()
        if not answer:
            return [capability for capability in CAPABILITIES if capability.key in chosen]
        if answer in ("r", "recommended"):
            chosen = {capability.key for capability in recommended_capabilities()}
            continue
        if answer in ("a", "all"):
            chosen = {capability.key for capability in CAPABILITIES}
            continue
        if answer in ("n", "none"):
            chosen = set()
            continue
        if answer.startswith("?"):
            show_details(answer[1:].strip())
            continue
        indices = parse_indices(answer)
        if indices is None:
            print(style(f"  Not understood: '{answer}'. {help_line}", "red"))
            continue
        for index in indices:
            chosen ^= {CAPABILITIES[index].key}


def parse_indices(text: str) -> list[int] | None:
    """'1 3,5-7' -> zero-based indices into CAPABILITIES, or None when it is not that form."""
    result: list[int] = []
    for part in text.replace(",", " ").split():
        low, _, high = part.partition("-")
        if not low.isdigit() or (high and not high.isdigit()):
            return None
        first, last = int(low), int(high or low)
        if not (1 <= first <= last <= len(CAPABILITIES)):
            return None
        result.extend(range(first - 1, last))
    return result


def show_details(which: str) -> None:
    if which:
        indices = parse_indices(which)
        if indices is None:
            print(style(f"  Choose 1-{len(CAPABILITIES)}.", "red"))
            return
    else:
        indices = list(range(len(CAPABILITIES)))
    for index in indices:
        capability = CAPABILITIES[index]
        tag = " (recommended)" if capability.recommended else ""
        print(f"\n  {index + 1}. {style(capability.title, 'bold')}{style(tag, 'yellow')}  "
              f"{style(capability.option, 'dim')}")
        print(wrap(capability.description))


def interactive_plan(args: argparse.Namespace, presets: list[str]) -> Plan:
    print(style("Caravan build wizard", "bold"))
    print("Builds the Caravan client with the capabilities you choose. Press Ctrl+C at any time to cancel.")
    steps = 4

    heading(1, steps, "Compiler preset")
    if args.preset:
        preset = args.preset
        print(f"  {preset} (--preset)")
    elif len(presets) == 1:
        preset = presets[0]
        print(f"  {preset}")
    else:
        preset = ask_choice("  Preset", presets, presets[0])

    heading(2, steps, "Capabilities")
    selection = start_selection(args, interactive=True)
    if args.load:
        print(f"  Starting from {args.load}")
    enabled = choose_capabilities(selection.enabled)

    # Settings given as flags are not asked again; loaded ones are offered as
    # the answers' defaults.
    heading(3, steps, "Settings of the chosen capabilities")
    built_in = {k: v for k, v in selection.built_in.items()
                if getattr(args, flag_attribute(next(e for e in BUILT_IN_FILES if e.variable == k)))}
    text_code_page = args.text_code_page
    clientinfo_name = args.clientinfo_name
    data_dir = Path(args.data).expanduser() if args.data else None
    asked = False
    for capability in enabled:
        if capability.key == "clientinfo" and clientinfo_name is None:
            print(f"\n  {style(capability.title, 'bold')}")
            clientinfo_name = ask_clientinfo_name(selection.clientinfo_name or DEFAULT_CLIENTINFO_NAME)
            asked = True
        for entry in BUILT_IN_FILES:
            if entry.capability == capability.key and entry.variable not in built_in:
                print(f"\n  {style(capability.title, 'bold')}")
                path = ask_built_in_file(entry, data_dir, selection.built_in.get(entry.variable))
                if path is not None:
                    built_in[entry.variable] = path
                asked = True
        if capability.key == "text-code-page" and text_code_page is None:
            print(f"\n  {style(capability.title, 'bold')}")
            text_code_page = ask_code_page(selection.text_code_page or DEFAULT_TEXT_CODE_PAGE)
            asked = True
    if not asked:
        print("  Nothing to set.")

    heading(4, steps, "Build")
    build_dir = Path(args.build_dir) if args.build_dir else default_build_dir(preset)
    print(f"  Build folder: {build_dir}")
    run_tests = args.tests or ask_yes_no("  Build and run the tests too?", False)
    if data_dir is None and system_name() == "Darwin":
        while True:
            answer = ask("  Copy caravan.app into your RO folder? Folder (empty: no)", "")
            if answer.lower() in ("", "n", "no"):
                break
            candidate = Path(answer).expanduser()
            if candidate.is_dir():
                data_dir = candidate
                break
            print(style(f"  {candidate} is not a folder.", "red"))
    print()
    return Plan(preset, enabled, build_dir, run_tests, data_dir, built_in,
                text_code_page if text_code_page is not None else DEFAULT_TEXT_CODE_PAGE,
                clientinfo_name or DEFAULT_CLIENTINFO_NAME)


# --- saved selections ------------------------------------------------------------------------
#
# A selection file keeps the capabilities and their settings, not the preset,
# build folder or RO folder: those belong to one machine, a selection can be
# shared. Built-in files are written relative to the selection file when they
# are beside it or below it, so a folder holding the JSON and its TOMLs can be
# moved or committed as one piece.

SELECTION_FORMAT = 1


@dataclass
class Selection:
    enabled: list[Capability] = field(default_factory=list)
    built_in: dict[str, Path] = field(default_factory=dict)  # CMake variable -> file
    text_code_page: int | None = None
    clientinfo_name: str | None = None


def load_selection(path: Path) -> Selection:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except OSError as error:
        raise SystemExit(f"--load: cannot read {path}: {error.strerror}") from None
    except ValueError as error:
        raise SystemExit(f"--load: {path} is not JSON: {error}") from None
    if not isinstance(data, dict) or data.get("format") != SELECTION_FORMAT:
        raise SystemExit(f"--load: {path} is not a Caravan selection (format {SELECTION_FORMAT})")

    def fail(what: str) -> SystemExit:
        return SystemExit(f"--load: {path}: {what}")

    keys = data.get("capabilities", [])
    if not isinstance(keys, list) or not all(isinstance(key, str) for key in keys):
        raise fail('"capabilities" must be a list of names')
    try:
        enabled = parse_capabilities(",".join(keys))
    except SystemExit as error:
        raise fail(str(error)) from None
    selection = Selection(enabled)

    settings = data.get("settings", {})
    if not isinstance(settings, dict):
        raise fail('"settings" must be an object')
    if "clientinfo_name" in settings:
        try:
            selection.clientinfo_name = parse_clientinfo_name(str(settings["clientinfo_name"]))
        except argparse.ArgumentTypeError as error:
            raise fail(f"clientinfo_name: {error}") from None
    if "text_code_page" in settings:
        try:
            selection.text_code_page = code_page(str(settings["text_code_page"]))
        except argparse.ArgumentTypeError as error:
            raise fail(f"text_code_page: {error}") from None
    files = settings.get("files", {})
    if not isinstance(files, dict):
        raise fail('"settings.files" must be an object')
    by_capability = {entry.capability: entry for entry in BUILT_IN_FILES}
    for key, text in files.items():
        entry = by_capability.get(key)
        if entry is None:
            raise fail(f"files: no built-in file for '{key}' (known: {', '.join(by_capability)})")
        file = (path.parent / Path(str(text)).expanduser()).resolve()
        if not file.is_file():
            raise fail(f"files.{key}: {file} is not a file")
        selection.built_in[entry.variable] = file
    return selection


def save_selection(plan: Plan, path: Path) -> None:
    keys = {capability.key for capability in plan.enabled}
    settings: dict[str, object] = {}
    if "clientinfo" in keys:
        settings["clientinfo_name"] = plan.clientinfo_name
    if "text-code-page" in keys:
        settings["text_code_page"] = plan.text_code_page
    folder = path.resolve().parent
    files: dict[str, str] = {}
    for entry in BUILT_IN_FILES:
        file = plan.built_in.get(entry.variable)
        if file is not None and entry.capability in keys:
            file = file.resolve()
            files[entry.capability] = file.relative_to(folder).as_posix() if file.is_relative_to(folder) else str(file)
    if files:
        settings["files"] = files
    data = {
        "format": SELECTION_FORMAT,
        "capabilities": [capability.key for capability in CAPABILITIES if capability.key in keys],
        "settings": settings,
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(f"Saved the selection to {path}")


def start_selection(args: argparse.Namespace, interactive: bool) -> Selection:
    """The capabilities and settings the flags (over --load) ask for.

    --none and --all replace everything; otherwise the loaded file, --recommended
    and --enable add up. With none of them the wizard starts from the
    recommended set and --yes from none (a plain build, as before).
    """
    loaded = load_selection(Path(args.load).expanduser()) if args.load else Selection()
    if args.none:
        enabled: list[Capability] = []
    elif args.all:
        enabled = list(CAPABILITIES)
    elif args.load or args.recommended or args.enable:
        enabled = list(loaded.enabled)
        if args.recommended:
            enabled += [c for c in recommended_capabilities() if c not in enabled]
        enabled += [c for c in parse_capabilities(args.enable or "") if c not in enabled]
    else:
        enabled = recommended_capabilities() if interactive else []
    built_in = {**loaded.built_in, **built_in_from_flags(args)}
    text_code_page = args.text_code_page if args.text_code_page is not None else loaded.text_code_page
    clientinfo_name = args.clientinfo_name if args.clientinfo_name is not None else loaded.clientinfo_name
    # A setting given on the command line turns its capability on; one only
    # loaded does not (it may belong to a capability the file leaves off).
    implied = [capability_by_key(entry.capability) for entry in BUILT_IN_FILES if getattr(args, flag_attribute(entry))]
    if args.text_code_page is not None:
        implied.append(capability_by_key("text-code-page"))
    if args.clientinfo_name is not None:
        implied.append(capability_by_key("clientinfo"))
    enabled += [c for c in implied if c not in enabled]
    enabled.sort(key=CAPABILITIES.index)
    return Selection(enabled, built_in, text_code_page, clientinfo_name)


def capability_by_key(key: str) -> Capability:
    return next(capability for capability in CAPABILITIES if capability.key == key)


def code_page(text: str) -> int:
    """argparse type and answer check: a positive code page number."""
    if not text.isdigit() or int(text) <= 0:
        raise argparse.ArgumentTypeError(f"'{text}' is not a code page number (e.g. 1252)")
    return int(text)


def parse_clientinfo_name(text: str) -> str:
    """argparse type and answer check: a file name inside the data folder, as CaravanFeatures.cmake accepts it."""
    name = text.strip().replace("/", "\\")
    allowed = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_. ()-\\")
    if (not name or not (name[0].isascii() and (name[0].isalnum() or name[0] == "_"))
            or not set(name) <= allowed or ".." in name or name.endswith("\\")):
        raise argparse.ArgumentTypeError(
            f"'{text}' is not a file name inside the data folder (letters, digits, _ . - ( ) spaces, "
            "/ between folders, no '..')")
    return text.strip().replace("\\", "/")


def ask_clientinfo_name(default: str = DEFAULT_CLIENTINFO_NAME) -> str:
    print(wrap("The file read as clientinfo.xml, relative to the data folder (loose or in a GRF). Servers often "
               "ship it under another name, e.g. sclientinfo.xml."))
    while True:
        answer = ask("     File name", default)
        try:
            return parse_clientinfo_name(answer)
        except argparse.ArgumentTypeError as error:
            print(style(f"     {error}", "red"))


def ask_code_page(default: int = DEFAULT_TEXT_CODE_PAGE) -> int:
    print(wrap("The code page: 1252 Western European (Portuguese, Spanish, French, German, ...), 1250 Central "
               "European, 1251 Cyrillic, 1254 Turkish."))
    while True:
        answer = ask("     Code page", str(default))
        try:
            return code_page(answer)
        except argparse.ArgumentTypeError as error:
            print(style(f"     {error}", "red"))


def flag_attribute(entry: BuiltInFile) -> str:
    return entry.flag.lstrip("-").replace("-", "_")


def built_in_from_flags(args: argparse.Namespace) -> dict[str, Path]:
    result: dict[str, Path] = {}
    for entry in BUILT_IN_FILES:
        text = getattr(args, flag_attribute(entry))
        if not text:
            continue
        path = Path(text).expanduser().resolve()
        if not path.is_file():
            raise SystemExit(f"{path} is not a file ({entry.flag})")
        result[entry.variable] = path
    return result


def ask_built_in_file(entry: BuiltInFile, data_dir: Path | None, default: Path | None = None) -> Path | None:
    print(wrap(entry.question))
    # Offer the loaded selection's file, else the RO folder's own file when the wizard knows the folder.
    if default is None and data_dir is not None and (data_dir / entry.name).is_file():
        default = data_dir / entry.name
    if default is not None:
        print(wrap('Answer "none" to build none in.'))
    while True:
        empty = "Caravan's default" if entry.capability in ("custom-paths", "service-fixes") else "none"
        answer = ask(f"     {Path(entry.name).name} to build in (empty: {empty})", str(default) if default else "")
        if not answer or answer.lower() in ("n", "no", "none"):
            return None
        path = Path(answer).expanduser().resolve()
        if path.is_file():
            return path
        print(style(f"     {path} is not a file.", "red"))


def print_plan(plan: Plan) -> None:
    print(style("Plan", "bold", "cyan"))
    print(f"  Preset:            {plan.preset}")
    print(f"  Build folder:      {plan.build_dir}")
    print("  Capabilities:")
    for capability in CAPABILITIES:
        if capability in plan.enabled:
            print(f"    {style('+', 'green', 'bold')} {capability.title}")
        else:
            print(style(f"    - {capability.title}", "dim"))
    if any(capability.key == "clientinfo" for capability in plan.enabled):
        print(f"  clientinfo.xml:    data/{plan.clientinfo_name}")
    if any(capability.key == "text-code-page" for capability in plan.enabled):
        print(f"  Text code page:    {plan.text_code_page}")
    for entry in BUILT_IN_FILES:
        if entry.variable in plan.built_in:
            print(f"  {Path(entry.name).name + ':':19}{plan.built_in[entry.variable]} (built in)")
    if plan.data_dir is not None:
        print(f"  Install into:      {plan.data_dir}")
    print("  Commands:")
    for command in plan.commands():
        print(style("    " + " ".join(shlex.quote(part) for part in command), "dim"))
    print()


def run(plan: Plan) -> int:
    for command in plan.commands():
        print("\n$ " + " ".join(shlex.quote(part) for part in command), flush=True)
        result = subprocess.run(command, cwd=REPO)
        if result.returncode != 0:
            print(f"\nFailed (exit code {result.returncode}): {' '.join(command[:3])} ...", file=sys.stderr)
            return result.returncode
    return 0


def install(plan: Plan) -> int:
    if plan.data_dir is None:
        return 0
    if system_name() != "Darwin":
        return 0
    app = plan.build_dir / "bin" / "caravan.app"
    if not plan.data_dir.is_dir():
        print(f"\n{plan.data_dir} is not a folder; caravan.app was not copied.", file=sys.stderr)
        return 1
    if not (plan.data_dir / "data.grf").exists() and not (plan.data_dir / "DATA.INI").exists():
        print(f"\nNote: {plan.data_dir} has no data.grf or DATA.INI; is it your RO folder?")
    target = plan.data_dir / "caravan.app"
    if target.exists():
        shutil.rmtree(target)
    shutil.copytree(app, target, symlinks=True)
    print(f"\nCopied caravan.app to {target}")
    return 0


def print_next_steps(plan: Plan) -> None:
    print("\nDone.")
    names = ", ".join(capability.title for capability in plan.enabled) or "none"
    print(f"Capabilities built in: {names}")
    executable = plan.build_dir / "bin" / ("caravan.exe" if system_name() == "Windows" else "caravan")
    data = shlex.quote(str(plan.data_dir)) if plan.data_dir else "<RO folder>"
    server = "" if any(c.key == "clientinfo" for c in plan.enabled) else " --server 127.0.0.1"
    print("Run it with:")
    print(f"  {shlex.quote(str(executable))} --data {data}{server} -t:<password> <account> M <server name>")
    if system_name() == "Darwin" and plan.data_dir is not None:
        print(f"  open -n {shlex.quote(str(plan.data_dir / 'caravan.app'))} --args{server} -t:<password> <account> M <server name>")
    if any(c.key == "clientinfo" for c in plan.enabled):
        print(f"The server and port are those of data/{plan.clientinfo_name} (this build ignores --server).")


def main() -> int:
    parser = argparse.ArgumentParser(description="Choose Caravan's capabilities, then configure and build the client.")
    parser.add_argument("--preset", help="CMake configure preset (default: the platform's first one)")
    parser.add_argument("--enable", help="comma-separated capabilities: " + ", ".join(c.key for c in CAPABILITIES))
    parser.add_argument("--recommended", action="store_true",
                        help="enable the recommended capabilities (all but " +
                             ", ".join(c.key for c in CAPABILITIES if not c.recommended) +
                             "); --enable adds to them")
    parser.add_argument("--all", action="store_true", help="enable every capability")
    parser.add_argument("--none", action="store_true", help="enable no capability (a plain build)")
    parser.add_argument("--build-dir", help="build folder (default: build/port/caravan-<preset>)")
    parser.add_argument("--tests", action="store_true", help="also build and run the tests")
    parser.add_argument("--data", help="macOS: copy caravan.app into this RO data folder")
    for entry in BUILT_IN_FILES:
        title = next(c.title for c in CAPABILITIES if c.key == entry.capability)
        parser.add_argument(entry.flag, help=f"a {Path(entry.name).name} to build into the client (turns on {title}; "
                                             f"the RO folder then needs no {entry.name})")
    parser.add_argument("--text-code-page", type=code_page, metavar="N",
                        help=f"the code page of the client's text for every langtype (turns on "
                             f"{capability_by_key('text-code-page').title}; default {DEFAULT_TEXT_CODE_PAGE})")
    parser.add_argument("--clientinfo-name", type=parse_clientinfo_name, metavar="NAME",
                        help=f"the file read as clientinfo.xml, relative to the data folder, e.g. sclientinfo.xml "
                             f"(turns on {capability_by_key('clientinfo').title}; default {DEFAULT_CLIENTINFO_NAME})")
    parser.add_argument("--load", metavar="FILE",
                        help="start from the capabilities and settings saved in this JSON file (--save); "
                             "--enable, --recommended and the setting flags add to it")
    parser.add_argument("--save", metavar="FILE",
                        help="save the chosen capabilities and settings to this JSON file (also with --dry-run)")
    parser.add_argument("--yes", "-y", action="store_true", help="no questions: use the flags and defaults, then build")
    parser.add_argument("--dry-run", action="store_true", help="show the plan and the commands, run nothing")
    parser.add_argument("--list", action="store_true", help="list the capabilities and exit")
    parser.add_argument("--cmake-args", action="store_true",
                        help="print the CMake -D options of the selection (the capability flags, --load) and exit, "
                             "for a configure of your own (CI)")
    args = parser.parse_args()

    if args.cmake_args:
        # The same selection rules as --yes, but only the options: the caller
        # runs cmake itself, e.g. with its preset's own build folder.
        selection = start_selection(args, interactive=False)
        keys = {capability.key for capability in selection.enabled}
        built_in = {entry.variable: selection.built_in[entry.variable] for entry in BUILT_IN_FILES
                    if entry.variable in selection.built_in and entry.capability in keys}
        plan = Plan("", selection.enabled, Path(), False, None, built_in,
                    selection.text_code_page or DEFAULT_TEXT_CODE_PAGE,
                    selection.clientinfo_name or DEFAULT_CLIENTINFO_NAME)
        print(" ".join(shlex.quote(definition) for definition in plan.cmake_definitions()))
        return 0

    if args.list:
        for capability in CAPABILITIES:
            tag = " (recommended)" if capability.recommended else ""
            print(f"{capability.key:18} {capability.option:32} {capability.title}{tag}")
            print(wrap(capability.description, indent="    "))
        return 0

    presets = available_presets()
    if args.preset and presets and args.preset not in presets:
        print(f"Note: '{args.preset}' is not a preset for {system_name()} ({', '.join(presets)}); using it anyway.")
    if not presets and not args.preset:
        print(f"No preset for {system_name()}; pass --preset.", file=sys.stderr)
        return 2

    try:
        if args.yes:
            preset = args.preset or presets[0]
            selection = start_selection(args, interactive=False)
            build_dir = Path(args.build_dir) if args.build_dir else default_build_dir(preset)
            keys = {capability.key for capability in selection.enabled}
            built_in = {entry.variable: selection.built_in[entry.variable] for entry in BUILT_IN_FILES
                        if entry.variable in selection.built_in and entry.capability in keys}
            plan = Plan(preset, selection.enabled, build_dir, args.tests,
                        Path(args.data).expanduser() if args.data else None, built_in,
                        selection.text_code_page or DEFAULT_TEXT_CODE_PAGE,
                        selection.clientinfo_name or DEFAULT_CLIENTINFO_NAME)
        else:
            plan = interactive_plan(args, presets)
        print_plan(plan)
        if args.save:
            save_selection(plan, Path(args.save).expanduser())
        elif not args.yes:
            answer = ask("Save these choices to a JSON file for --load? File (empty: no)", "")
            if answer and answer.lower() not in ("n", "no"):
                save_selection(plan, Path(answer).expanduser())
        if args.dry_run:
            return 0
        if not args.yes and not ask_yes_no("Start the build?", True):
            print("Nothing was built.")
            return 0
    except (Abort, KeyboardInterrupt):
        print("\nCancelled; nothing was built.")
        return 130

    if shutil.which("cmake") is None:
        print("cmake was not found on PATH.", file=sys.stderr)
        return 2
    status = run(plan)
    if status == 0:
        status = install(plan)
    if status == 0:
        print_next_steps(plan)
    return status


if __name__ == "__main__":
    os.chdir(REPO)
    sys.exit(main())
