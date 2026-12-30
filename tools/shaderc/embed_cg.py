#!/usr/bin/env python3
"""Generate a C++ header embedding all shaders/cg/*.cg sources for tools/shaderc."""
import sys
from pathlib import Path

cg_dir = Path(sys.argv[1])
out_hdr = Path(sys.argv[2])
out_hdr.parent.mkdir(parents=True, exist_ok=True)

files = sorted(cg_dir.glob("*.cg"))
inc_files = sorted(cg_dir.glob("*.cgh"))

lines = [
    "#pragma once",
    "#include <cstddef>",
    "struct EmbeddedShader {",
    "    const char* name;",
    "    const char* out_gxp;",
    "    int is_fragment;",
    "    const char* source;",
    "    size_t length;",
    "};",
    "struct EmbeddedInclude {",
    "    const char* name;",
    "    const char* source;",
    "    size_t length;",
    "};",
    "static const EmbeddedInclude kEmbeddedIncludes[] = {",
]
for p in inc_files:
    src = p.read_text(encoding="utf-8")
    lines.append(f'    {{"{p.name}", R"CG({src})CG", {len(src)}}},')
lines.append("};")
lines.append(f"static constexpr size_t kEmbeddedIncludeCount = {len(inc_files)};")
lines.append("static const EmbeddedShader kEmbeddedShaders[] = {")
for p in files:
    src = p.read_text(encoding="utf-8")
    stem = p.stem
    is_frag = 1 if stem.endswith("_f") else 0
    lines.append(f'    {{"{p.name}", "{stem}.gxp", {is_frag}, R"CG({src})CG", {len(src)}}},')
lines.append("};")
lines.append(f"static constexpr size_t kEmbeddedShaderCount = {len(files)};")
out_hdr.write_text("\n".join(lines) + "\n", encoding="utf-8")
print(f"Embedded {len(files)} Cg shaders and {len(inc_files)} headers -> {out_hdr}")
