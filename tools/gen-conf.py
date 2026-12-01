#!/usr/bin/env python3
"""Write the PipeWire filter chain that eqOmarchy retunes at runtime.

Every band owns a low shelf, a peak and a high shelf biquad. The one matching
the band's current type carries its gain; the other two sit at 0 dB, which makes
them transparent. That way changing a band's type never needs a reload.

Run from the repository root: tools/gen-conf.py
"""
from pathlib import Path

BANDS = 16
OUT = Path(__file__).resolve().parent.parent / "pkgbuild" / "60-eqomarchy.conf"

nodes = [
    '{ type = builtin name = pre label = bq_highshelf '
    'control = { "Freq" = 0.0 "Q" = 0.5 "Gain" = 0.0 } }'
]
links = []
previous = "pre"

for index in range(BANDS):
    for suffix, label in (("ls", "bq_lowshelf"), ("pk", "bq_peaking"), ("hs", "bq_highshelf")):
        name = f"b{index}{suffix}"
        nodes.append(
            f'{{ type = builtin name = {name} label = {label} '
            f'control = {{ "Freq" = 1000.0 "Q" = 1.4 "Gain" = 0.0 }} }}'
        )
        links.append(f'{{ output = "{previous}:Out" input = "{name}:In" }}')
        previous = name

node_text = "\n".join(f"                    {node}" for node in nodes)
link_text = "\n".join(f"                    {link}" for link in links)

OUT.write_text(f"""# eqOmarchy: a 16 band parametric equalizer as a virtual sink.
#
# The app retunes the "bNls:Freq", "bNpk:Gain" ... control ports while audio
# runs, so this file only has to be right once. It is loaded at PipeWire start;
# a change here needs: systemctl --user restart pipewire
context.modules = [
    {{ name = libpipewire-module-filter-chain
        args = {{
            node.description = "eqOmarchy"
            media.name = "eqOmarchy"
            filter.graph = {{
                nodes = [
{node_text}
                ]
                links = [
{link_text}
                ]
            }}
            audio.channels = 2
            audio.position = [ FL FR ]
            capture.props = {{
                node.name = "eqomarchy.sink"
                media.class = Audio/Sink
                node.description = "eqOmarchy"
            }}
            playback.props = {{
                node.name = "eqomarchy.out"
                node.passive = true
            }}
        }}
    }}
]
""")

print(f"wrote {OUT}")
