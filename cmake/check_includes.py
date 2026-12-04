"""Enforce the allowed direct includes between first-party C++ layers."""
import re
import sys
from bisect import bisect_right
from pathlib import Path


LAYERS = {
    "App": {"Bridge", "Contracts", "Render", "Serialization", "UI", "UIProxy"},
    "UI": {"Contracts", "UIProxy"},
    "UIProxy": {"Contracts"},
    "Contracts": set(),
    "Bridge": {"Command", "Contracts", "Model", "Persistence", "VSC"},
    "Command": {"Contracts", "Model"},
    "Model": {"Contracts"},
    "Persistence": {"Contracts", "Model", "Serialization", "VSC"},
    "Serialization": {"Contracts", "Model"},
    "VSC": {"Contracts", "Model"},
    "Render": {"Contracts"},
}
ENTRY_POINT = {"App", "Render", "UI"}
CPP_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inc", ".ipp", ".inl", ".tpp"}
COMMENTS_AND_STRINGS = re.compile(r'''//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*' ''', re.X)
INCLUDE = re.compile(r"(?m)^[ \t]*#[ \t]*(include(?:_next)?|import)\b([^\n]*)")
HEADER = re.compile(r'^\s*(?:"([^"]+)"|<([^>]+)>)\s*$')


def includes(source):
    # C++ joins continued lines before removing comments. Keep their offsets
    # to report physical source lines after checking the logical directives.
    continuations = [match.start() - 2 * index
                     for index, match in enumerate(re.finditer(r"\\\n", source))]
    source = source.replace("\\\n", "")
    source = COMMENTS_AND_STRINGS.sub(
        lambda match: re.sub(r"[^\n]", " ", match[0]) if match[0].startswith("/") else match[0], source
    )
    for match in INCLUDE.finditer(source):
        prefix = source.rfind("\n", 0, match.start()) + 1
        line = source.count("\n", 0, prefix) + bisect_right(continuations, prefix - 1) + 1
        header = HEADER.fullmatch(match[2])
        yield line, (header[1] or header[2]) if header and match[1] != "include_next" else None


def check(root):
    errors = []
    for path in sorted(root.rglob("*")):
        if not path.is_file() or path.suffix not in CPP_SUFFIXES:
            continue
        relative = path.relative_to(root)
        layer = relative.parts[0] if len(relative.parts) > 1 else "<entry point>"
        if layer not in LAYERS and relative != Path("main.cpp"):
            errors.append(f"{path}:1: no include policy for {layer}")
            continue
        allowed = ENTRY_POINT if layer == "<entry point>" else LAYERS[layer] | {layer}
        for line, header in includes(path.read_text(encoding="utf-8")):
            if header is None:
                errors.append(f"{path}:{line}: use a literal #include for layer checking")
                continue
            targets = {(base / header).resolve() for base in (path.parent, root, root.parent)}
            for target in sorted(targets):
                if not target.is_file() or not target.is_relative_to(root):
                    continue
                dependency = target.relative_to(root).parts[0]
                if dependency not in allowed:
                    errors.append(f'{path}:{line}: {layer} cannot include {dependency} ({header})')
                    break
    return errors


if __name__ == "__main__":
    failures = check(Path(sys.argv[1]).resolve())
    if failures:
        sys.exit("\n".join(failures))
