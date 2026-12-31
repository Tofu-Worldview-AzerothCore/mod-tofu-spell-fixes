# mod-tofu-spell-fixes

Makes class spells do what their tooltips say, where the server fell short of the text or applied it twice.

<!-- screenshot: Windfury Weapon rank 8 tooltip beside two extra attacks in the combat log (docs/mod-tofu-spell-fixes.png) -->

- Glyphs and talents that did nothing now work, such as Glyph of Envenom, Glyph of Trueshot Aura, and Focused Fire.
- Bonuses that counted twice count once, such as Lava Lash with Flametongue and Restorative Totems.
- Windfury Weapon gives each rank its own attack power.
- Life Tap, Fel Armor, Molten Armor, and Army of the Dead follow their texts.

## Install

Clone into `modules/` of your AzerothCore source, re-run CMake, and rebuild.

Requires SQL, not yet in this repo, that binds these scripts in `spell_script_names`, removes the core scripts they replace, and adds four helper spells to `spell_dbc`.

MIT License. Part of [Tofu Worldview](https://github.com/Tofu-Worldview-AzerothCore).
