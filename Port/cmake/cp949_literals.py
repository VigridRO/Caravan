"""Re-encode the narrow string / character literals of a UTF-8 C++ source file
as CP949 octal escapes, for compilers without a CP949 execution charset (Clang).

The matching build compiles Source/ with `/source-charset:utf-8
/execution-charset:.949` (MSVC) and the GCC port build with
`-fexec-charset=CP949`: a literal such as "메시지" becomes its CP949 bytes. Clang
can only emit UTF-8, so for Clang the port compiles a copy of each affected
unit in which every non-ASCII character inside a narrow literal is replaced by
the octal escapes of its CP949 encoding ("\270\336\275\303\301\366"). A universal
character name (\\uXXXX, \\UXXXXXXXX) above ASCII is converted the same way,
because MSVC also applies the execution charset to it. The result
is the same bytes, and the same sizeof() of each literal, as the other
compilers produce. Octal escapes are used because they are at most three digits
long and so can never swallow a following character, unlike \\x escapes.

Untouched: comments, wide / UTF literals (L"", u"", U"", u8"": MSVC does not
apply the execution charset to them), and everything outside literals.
Characters that CP949 cannot represent become '?', as with MSVC (C4566).

Usage:
  cp949_literals.py convert <input.cpp> <output.cpp>
  cp949_literals.py list <directory>    prints the .cpp files below it that need converting
"""
import re
import sys
from pathlib import Path


HEX_DIGITS = "0123456789abcdefABCDEF"
UNIVERSAL_NAME = re.compile(rb"\\(u[0-9a-fA-F]{4}|U[0-9a-fA-F]{8})")


def needs_conversion(data: bytes) -> bool:
    return any(byte >= 0x80 for byte in data) or UNIVERSAL_NAME.search(data) is not None


def encode_char(char: str) -> str:
    try:
        encoded = char.encode("cp949")
    except UnicodeEncodeError:
        encoded = b"?"
    return "".join(f"\\{byte:03o}" for byte in encoded)


def convert(text: str) -> str:
    out = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]

        # Comments are copied verbatim.
        if text.startswith("//", i):
            end = text.find("\n", i)
            end = n if end < 0 else end
            out.append(text[i:end])
            i = end
            continue
        if text.startswith("/*", i):
            end = text.find("*/", i + 2)
            end = n if end < 0 else end + 2
            out.append(text[i:end])
            i = end
            continue

        # Identifiers and pp-numbers are copied whole, so a digit separator
        # (1'000) or a literal prefix (L, u8, ...) is never mistaken for a quote.
        if c.isalnum() or c == "_" or (c == "." and i + 1 < n and text[i + 1].isdigit()):
            start = i
            number = c.isdigit() or c == "."
            while i < n:
                ch = text[i]
                if ch.isalnum() or ch == "_" or (number and ch in ".'"):
                    i += 1
                elif number and ch in "+-" and text[i - 1] in "eEpP":
                    i += 1
                else:
                    break
            token = text[start:i]
            out.append(token)
            # A prefix directly followed by a quote: wide/UTF literals stay as is.
            if i < n and text[i] in "\"'" and token in ("L", "u", "U", "u8"):
                i = copy_literal(text, i, out, convert_chars=False)
            elif i < n and text[i] == '"' and token in ("R", "LR", "uR", "UR", "u8R"):
                raise SystemExit("raw string literals are not supported by cp949_literals.py")
            continue

        if c in "\"'":
            i = copy_literal(text, i, out, convert_chars=True)
            continue

        out.append(c)
        i += 1
    return "".join(out)


def copy_literal(text: str, i: int, out: list, convert_chars: bool) -> int:
    quote = text[i]
    out.append(quote)
    i += 1
    n = len(text)
    while i < n:
        c = text[i]
        if c == "\\" and i + 1 < n:
            width = {"u": 4, "U": 8}.get(text[i + 1], 0)
            digits = text[i + 2:i + 2 + width]
            if convert_chars and width and len(digits) == width and all(d in HEX_DIGITS for d in digits) and int(digits, 16) >= 0x80:
                out.append(encode_char(chr(int(digits, 16))))
                i += 2 + width
                continue
            out.append(text[i:i + 2])
            i += 2
            continue
        if c == quote:
            out.append(c)
            return i + 1
        if c == "\n":
            # Unterminated literal (should not happen in valid code): stop here.
            return i
        out.append(encode_char(c) if convert_chars and ord(c) >= 0x80 else c)
        i += 1
    return i


def main() -> None:
    if len(sys.argv) == 4 and sys.argv[1] == "convert":
        source = Path(sys.argv[2])
        target = Path(sys.argv[3])
        text = source.read_text(encoding="utf-8")
        target.parent.mkdir(parents=True, exist_ok=True)
        converted = convert(text)
        if not target.exists() or target.read_text(encoding="utf-8") != converted:
            target.write_text(converted, encoding="utf-8", newline="")
    elif len(sys.argv) == 3 and sys.argv[1] == "list":
        # Walks the directory itself: ~900 paths would overflow a Windows command line.
        for path in sorted(Path(sys.argv[2]).rglob("*.cpp")):
            if needs_conversion(path.read_bytes()):
                print(path.as_posix())
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
