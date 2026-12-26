# Unforgiven

A turn-based combat prototype for Unreal Engine 5.9.

## How to run

![The main menu with the 9 stages](Docs/main_menu.webp)

You need Windows, Unreal Engine 5.9, and Visual Studio 2022 with the **Game development with C++** workload. Keep the project in a short path like `C:\Games\Unforgiven`, because the build fails when paths get longer than 260 characters.

**In the editor:** double-click `Unforgiven.uproject`, then press **Play** (Alt+P). If Unreal says that modules are missing, click **Yes** to build them.

**With commands:** open the project folder in File Explorer, type `powershell` in the address bar and press Enter. Run the commands in that window, in this order.

1. Find Unreal Engine on this computer:

```powershell
$UE = @(
  (Get-ItemProperty "HKCU:\SOFTWARE\Epic Games\Unreal Engine\Builds" -ErrorAction SilentlyContinue)."5.9"
  ((Get-Content "$env:ProgramData\Epic\UnrealEngineLauncher\LauncherInstalled.dat" -Raw -ErrorAction SilentlyContinue | ConvertFrom-Json).InstallationList | Where-Object AppName -eq "UE_5.9").InstallLocation
  "C:\Program Files\Epic Games\UE_5.9"
) | Where-Object { $_ -and (Test-Path "$_\Engine") } | Select-Object -First 1
$UE
```

It shows the folder it found. If it shows nothing, type the folder yourself. It is the one that has `Engine` inside, for example `$UE = "D:\Games\UE_5.9"`.

2. Build the game (the first time, and after every change to the C++ code):

```powershell
& "$UE\Engine\Build\BatchFiles\Build.bat" UnforgivenEditor Win64 Development "-Project=$PWD\Unforgiven.uproject" -WaitMutex
```

3. Start the game in its own window:

```powershell
& "$UE\Engine\Binaries\Win64\UnrealEditor.exe" "$PWD\Unforgiven.uproject" -game -windowed -ResX=1280 -ResY=720
```

Then pick one of the 9 stages in the main menu.

| Key | Action |
|---|---|
| Arrows / WASD, or the mouse | Move in menus, pick a target |
| Enter / Space / E, or click | Confirm |
| Backspace / Q, or right click | Back |
| 1 to 9 | Start that stage |
| M / Tab | In-game menu (resume, restart, main menu) |
| T | Auto-battle on or off |
| F | Battle speed: 1x, 2x, 3x |
| R | Restart the fight |
| G | Enemy level: 15, 45, 70 or 90 (stages 1 to 3 only) |
| [ and ] | Party level down or up by 5 |
| F5 | Reload `combat.json` and restart |

## Mechanics

### Turns and Edge

![Wren hits a weakness and gets a red flickering Edge. The bar at the top is the turn order](Docs/edge.webp)

Everyone takes turns on one timeline, and faster fighters act more often. The bar at the top shows the next 10 turns.

Each action spends 1 **Edge**. When your Edge runs out, your turn ends. A character has 1 Edge per turn (2 from Lv 61), an elite has 2, and a boss has 1 to 3, plus extra from its phases, its helpers and high levels.

| What your action did | What happens to your Edge |
|---|---|
| Hit a weakness, or a critical hit | +1 **flickering** Edge, if you spent a solid one |
| Was dodged | Lose 1 more |
| Was blocked | Lose 2 more. The blocker's next turn comes sooner |
| Was drained | Lose all. The target heals and acts sooner, and your next turn comes later |
| Was repelled | Same as drained, but the hit lands on **you** instead of healing the target |

- **Flickering Edge** (red) is an extra action, but it can't earn another one. Using it makes your next turn come a little later.
- Elites and bosses that block, drain or repel you also start their next turn with +1 Edge.
- Enemies earn and lose Edge in the same way.

### Actions

![Wren's turn: her portrait and the action menu, the party's status, and the battle log](Docs/actions.webp)

The panel at the bottom left is the menu of the character whose turn it is. Beside it are the party's HP, SP, Focus and Edge, and the battle log. The plates on the right show each enemy's HP, Guard, Edge and known weaknesses.

| Action | What it does |
|---|---|
| Attack | A free weapon hit. +1 Focus, once per turn |
| Skills | Cost SP. Ash pays with HP instead |
| Burst | A character's strongest move. Costs 3 Focus and never earns Edge |
| Defend | Ends the turn. Half damage, +1 Focus, and your next turn comes 30% sooner. Enemies can't earn Edge from you. If you are attacked, your next turn gets +1 flickering Edge |
| Pass | Ends the turn and gives 1 flickering Edge to the next ally |
| Item | At most 10 of each item per battle |
| Swap | Free, once per turn. A reserve takes over and keeps the Edge that is left |
| Flee | 60% chance. Not possible against bosses |

Every action except Defend and Pass takes the same time. Small, Normal, Heavy and Ultra only say how hard a skill hits.

### Damage

![Grey hits Oilmaw with Light. It is weak to Light, so the hits do more damage](Docs/damage.webp)

- **Types:** Slash, Pierce, Blunt, Fire, Ice, Electric, Wind, Light, Dark and Primordial.
- A target can be weak to a type, resist it, block it, drain it or repel it. You find out by hitting it.
- Only physical attacks can be dodged. Spells always hit, and they crit only with Poise.
- **Primordial** always lands and ignores weaknesses and blocks, but it never earns Edge.
- **Levels:** the lower-level side takes 1% more damage per level, up to +50%.

### Guard and Break

![The last Guard shield is gone: BREAK! The hits after it do more damage](Docs/break.webp)

The shields on an enemy are its **Guard**. A hit on a weakness removes 1, and Blunt removes 2. At 0 the enemy is **Broken**: it takes 50% more damage, loses its next turn, and any attack it was charging is cancelled.

### Poise

![Wren dodges the wolf's bite (MISS)](Docs/poise.webp)

Hitting a weakness, dodging, or blocking an attack gives a 75% chance of **Poise**. It adds 50% Evade, and your next attack is a sure critical hit. Party members, elites and bosses can have it.

### Big enemy attacks

![The Storm Seraph is charging. Its red plate says what comes next](Docs/charging.webp)

When a boss shows **CHARGING**, or an enemy uses **Empower**, a huge hit comes next. Defend, or Break the enemy to stop it.

### Skills

![Isel's 8 skills, her status, and what the selected skill does](Docs/skills.webp)

While you choose a skill, the party and the log make room for that character's status and the full details of the skill: targets, hits, power, extra effects and cost.

- Each character has 8 skill slots, and passive skills use a slot too. The game fills the slots by itself.
- **Unique** skills unlock from Lv 61. The final ones work once per battle.
- **Attune** (Wren only, from Lv 14): spend 1 Edge to change her weaknesses and resistances.

### Stages

![All 9 stages, 1 to 9 from left to right, top to bottom](Docs/stages.webp)

| Stage | Enemy | Special rule |
|---|---|---|
| 1 | Thornreach patrol | Practice: normal enemies |
| 2 | Frost Golem | Practice: an elite |
| 3 | Thornmother | Practice: a boss. +1 Edge below half HP |
| 4 | Oilmaw, Lv 14 | Weak to Fire and Light. Below half HP, Fire heals it |
| 5 | Warden Seven, Lv 30 | Changes shape every turn: one repels Slash, the other repels Ice |
| 6 | Storm Seraph, Lv 59 | Each bell gives it 1 Edge and takes 20% off your damage |
| 7 | The Demon King, Lv 66 | Light after Dark, or Dark after Light, hits 40% harder |
| 8 | Sir Halden, Lv 68 | Blocks the last 3 moves used on him, so don't repeat yourself |
| 9 | Lumen, Lv 70 | Each lantern takes 25% off your damage and heals it. Break them first |

You lose when your own party falls. In stages 4 and 5 a guest, Grey, fights by himself.

## Map

The project has one map, `Content/Maps/Battle`, and it opens by itself. It holds one actor, **BattleStage**, which controls how the fights look.

![The map in the editor](Docs/editor.webp)

1. Click a fighter in the viewport, or **BattleStage** in the Outliner.
2. Drag a blue diamond to move a fighter, or change a setting in the Details panel.
3. Press **Play** to see it, and **Ctrl+S** to keep it.

| Details group | What you can change |
|---|---|
| 1 Preview | Which stage you see in the viewport |
| 2 Fighter spots | Where the party, bosses, enemies and helpers stand |
| 3 Main menu | Title and subtitle, or skip the menu |
| 4 Battle screen | Move or hide panels, fighter size, portrait size, shaking, and the wait before the Victory window after a boss (6 seconds) |
| 5 Colors | Text and bar colors |
| 6 Pictures and fonts | Your own textures and fonts |

Spots are shared: moving a boss moves it in every boss fight. Damage, skills and enemy stats are not in the map. They are in `Content/ProtoData/combat.json`.
