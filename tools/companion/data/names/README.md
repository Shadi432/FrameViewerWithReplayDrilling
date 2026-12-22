# Move name tables

`<Character>.json` maps the game's internal action names to the input players use, for characters whose internal
names don't say which move they are (Elphelt's `ELP_Special4` is `214H`). The companion app adds Dustloop's move name
for specials and supers ("Bomb-Bomb Chocolat 214H").

Only add an entry once it's been checked against a recording: the inputs just before the move starts in `context.csv`
and `as_recorded`. Use the concrete input (`236S`, not Dustloop's `236S/H`), written as Dustloop writes it. Normals
(`NmlAtk...`), common actions and specials whose internal name matches Dustloop's name are named by rule and don't
need entries; the app also learns the rest from the library's recordings (`names.py`).
