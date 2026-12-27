# FindInMedia icon

Edit `FindInMedia.svg`. The waveform, rim and lighting are vector elements.
`icon-design.json` lists the Qt runtime PNG, Windows resource frames and
Mac bundle icon. macOS draws the small sizes from the larger entries to
avoid a gray backing in Finder.

From this directory, set `ICON_DESIGN_SKILL` to your AgentSkills
`skills/icon-design` directory and run the following with uv.

```sh
uv run --script "$ICON_DESIGN_SKILL/scripts/icons.py" icon-design.json
uv run --script "$ICON_DESIGN_SKILL/scripts/icons.py" icon-design.json --check
```

Check in the generated files with the SVG. The build uses the tracked assets.
