# Kenshi_Black_Flash_mod
public repo for my black flash mod this should contain all the code used for the making of this mod
# Black_Flash

A Kenshi mod (RE_Kenshi / KenshiLib plugin). Martial attacks can land
critical hits: extra damage, extra stagger, a custom sound, a speech
bubble and a black-and-red lightning effect. Reminiscent of the black flash from hit anime jujutsu kaisen

## What the plugin does
- Hooks `CharacterHuman::_NV_hitByMeleeAttack` to roll crits for unarmed attackers.
- Plays a sound, shows a speech bubble and spawns a particle effect on crits that land.
- At startup, copies three effect files from its own mod folder into
  Kenshi's `data\particles` folders (scripts, materials, textures).
  `installEffectFiles()` in crit.cpp does this. It copies nothing else,
  makes no network connections and writes nothing outside the game folder.

## Building
- Visual Studio with the Visual C++ 2010 (v100) x64 toolset
- KenshiLib 0.5.0 and Boost 1.60 (headers and libs)
- Configuration: Release | x64, whole program optimization on, /MD
- Link against kenshilib.lib
- Output: a DLL, listed in RE_Kenshi.json under "Plugins"

## Files
- `crit.cpp`: the whole plugin
- `RE_Kenshi.json`: tells RE_Kenshi which DLL and soundbank to load
- the .pu, .material and .png files: the particle effect
