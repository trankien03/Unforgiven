#pragma once

#include "CoreMinimal.h"

/**
 * Plain data for the combat prototype. Everything here is loaded from Content/ProtoData/combat.json,
 * so balance changes need no rebuild (press F5 in the prototype to reload).
 */

/** Primordial has no affinity: it is never weak, resisted, blocked, drained or dodged. Keep it right after the types that do. */
enum class EDmg : uint8 { Slash, Pierce, Blunt, Fire, Ice, Wind, Electric, Light, Dark, Primordial, None };

enum class EStatus : uint8
{
	// Bad
	Burn, Chill, Unsteady, Shock, Poison, Bleed, Blind, Silence, Sleep, Confusion, Charm, Fear, Weaken, Brittle, Curse,
	// Good
	Regen, Haste, Ward, Bravery, Protect, Shell, Keen, Veil, Poise,
	// Skill helpers
	Taunt, EvadeUp, Counter, Unbreakable, SureDodge, Overcharge, Empower, Defending, Unraveled, Vigil, Oath,
	Count
};

enum class ESkillKind : uint8 { Damage, Heal, Buff, Status, Utility, Passive };

/** A label for how hard a skill hits. It changes nothing else: every move takes the same time. */
enum class ETier : uint8 { None, Small, Normal, Heavy, Ultra, Burst };

/** Relative to the user: "Enemy" means the other side. */
enum class ETarget : uint8 { Enemy, AllEnemies, RandomEnemies, Ally, AllAllies, Self, FallenAlly, OtherAlly };

namespace Combat
{
	const TCHAR* DmgName(EDmg Type);
	EDmg ParseDmg(const FString& Text);
	const TCHAR* StatusName(EStatus Status);
	const TCHAR* StatusShort(EStatus Status);
	EStatus ParseStatus(const FString& Text);
	bool IsBad(EStatus Status);
	bool IsControl(EStatus Status);
	bool IsStacking(EStatus Status);
	int32 MaxStacks(EStatus Status);
	int32 DefaultTurns(EStatus Status);
	/** Damage types a unit can be weak to, block, etc. (all except Primordial). */
	const TCHAR* TierName(ETier Tier);
	constexpr int32 MaxLevel = 99;
	constexpr int32 MaxStat = 200;
	constexpr int32 SkillSlots = 8;   // active and passive skills together
	constexpr int32 NumAffinityTypes = static_cast<int32>(EDmg::Primordial);
	inline bool IsPhysical(EDmg Type) { return Type == EDmg::Slash || Type == EDmg::Pierce || Type == EDmg::Blunt; }
}

struct FStatusApply
{
	EStatus Status = EStatus::Count;
	float Chance = 1.f;   // 1 = always
	int32 Turns = 0;      // 0 = the status's default
	int32 Stacks = 1;
	float Value = 0.f;    // EvadeUp: how much Evade
};

struct FSkillDef
{
	FString Id, Name, Desc;
	ESkillKind Kind = ESkillKind::Damage;
	EDmg Type = EDmg::None;
	ETarget Target = ETarget::Enemy;
	int32 SPCost = 0;
	float HPCostPct = 0.f;
	int32 FocusCost = 0;
	float Power = 0.f;
	int32 Hits = 1;
	int32 BonusHits = 0;
	bool bBurst = false;
	bool bTelegraph = false;
	int32 Unlock = 1;     // character level at which it is learned
	FString Flame;        // the Heartflame that teaches it: "II-5" = Heartflame II at Lv 5
	TArray<FStatusApply> Statuses;
	TArray<FString> Specials;   // "push:30", "cleanse", ...

	bool Has(const FString& Key) const;
	float Value(const FString& Key, float Default = 0.f) const;
	FString Text(const FString& Key) const;
	ETier Tier() const;
};

/** One Heartflame: +1 to both stats at each listed character level, and the affinities Wren gets while attuned to it. */
struct FFlameStats
{
	FString Name;
	int32 Unlock = 1;
	TMap<EDmg, float> Affinity;   // only Wren's: replaces her own
	TArray<FString> Stats;
	TArray<int32> Levels;
};

/** One of the shapes a boss switches between, a new one each turn. */
struct FStanceDef
{
	FString Name;
	TMap<EDmg, float> Affinity;
};

/** What changes when a boss drops below a share of its HP. Anything left empty stays as it was. */
struct FPhaseDef
{
	float Below = 0.5f;
	FString Name, Line, Art;          // shown when the phase starts
	TMap<EDmg, float> Affinity;
	TArray<FStanceDef> Stances;
	TArray<FString> Skills;
	TArray<float> SkillWeights;
	int32 Edge = 0;                   // extra solid Edge
	int32 ReadMoves = -1;             // -1 = same as before
};

struct FUnitDef
{
	FString Id, Name, Mechanic, BurstSkill;
	// ---- Story fights
	bool bGuest = false;        // fights beside the party, but the game controls them
	bool bPerson = false;       // a boss that is a person: drawn 1.5 times as big as the party, not in monster size
	bool bBound = false;        // a boss's helper: falls when the boss does
	int32 ReadMoves = 0;        // blocks any skill that is among the last N used on it (Halden)
	float AllyShield = 0.f;     // takes this much less damage for each living helper
	float AllyHeal = 0.f;       // heals this share of Max HP per living helper at the start of its turn
	int32 EdgePerAlly = 0;      // extra solid Edge for each living helper
	int32 DeathFocus = 0;       // when it falls, everyone in the party gains this much Focus
	TArray<FPhaseDef> Phases;   // from high HP to low
	TArray<FStanceDef> Stances;
	bool bEnemy = false;
	bool bBoss = false;
	bool bElite = false;
	int32 Level = 1;
	int32 BaseHP = 100;   // party: base HP (Max HP adds Endurance and Strength); enemies: their Max HP
	int32 MaxSP = 0;
	int32 TopSP = 0;      // party: Max SP at level 99 (grows in a straight line from MaxSP at level 1)
	int32 STR = 10, DEX = 10, MAG = 10, END = 10, AGI = 10, LCK = 10, SPD = 100;
	int32 Guard = 0;
	int32 Edge = 1;   // solid Edge at the start of every turn
	int32 Phase2Edge = 0;  // extra ones below half HP (bosses)
	TArray<FString> Passives;   // "head_start", "riposte", "second_wind"
	// ---- Levels. Party: stats grow in a straight line from level 1 to 99. Enemies: the stats above are for Level, and scale.
	TMap<FString, FVector2f> Growth;      // "str" -> (level 1, level 99)
	TArray<FString> Points;               // Wren: where her points go each level
	TArray<FFlameStats> Flames;
	TMap<FString, int32> LearnedPassives; // passive -> character level
	TArray<FString> Prefer;               // party: skills in the order they should fill the 8 slots
	TArray<FString> PreferCombo;          // the same for the simulator's combo player: these first, then prefer
	TArray<FString> PassiveSkills;        // equipped passive skills
	TArray<FString> Mods;                 // what those passives do: "p_type:Fire", "p_hit:0.1"
	float BlockChance = 0.f;
	EDmg Weapon = EDmg::Blunt;
	TMap<EDmg, float> Affinity;
	TArray<FString> Skills;
	TArray<float> SkillWeights;
	FLinearColor Color = FLinearColor::White;

	int32* Stat(const FString& Key);
	/** Total of a passive's value ("p_hit"), 0 if not equipped. */
	float Mod(const TCHAR* Key) const;
	bool HasMod(const FString& Mod) const { return Mods.Contains(Mod); }
	bool HasPassive(const TCHAR* Passive) const { return Passives.Contains(Passive); }
	float AffinityOf(EDmg Type) const { const float* Found = Affinity.Find(Type); return Found ? *Found : 1.f; }
};

struct FItemDef
{
	FString Id, Name, Effect;
	float Amount = 0.f;
	float Share = 0.f;   // Ether: gives this part of max SP, but never less than Amount
	int32 Count = 0;
	int32 SPFor(int32 MaxSP) const { return FMath::RoundToInt(FMath::Max(Amount, Share * MaxSP)); }
};

struct FEncounterDef
{
	FString Id, Name;
	TArray<FString> Enemies, Party, Guests, Reserve;   // a guest is controlled by the game
	int32 Level = 15;
	bool bStory = false;   // always fought at its own level; the G key and tuning.fightLevels don't change it
	FString Intro;         // one line about the fight
};

struct FTuning
{
	float DamageScale = 3.f, EnemyDamageMult = 1.f, HealScale = 2.f, WeakMult = 1.5f, BreakMult = 1.5f, CritMult = 1.5f, DrainHeal = 0.5f;
	float PoiseChance = 0.75f, PoiseEvade = 0.5f;
	float EvadeCap = 0.4f, EvadeCapPoise = 0.75f, CritCap = 0.4f, BaseHit = 0.95f, BaseCrit = 0.05f, FleeChance = 0.6f;
	int32 PoiseMaxTurns = 3, TurnDelay = 100, DefendDelay = 70, MaxFocus = 5, BreakPush = 0;
	// Every move takes TurnDelay (at Speed 100). Nothing about the move changes it.
	int32 FlickerDelay = 20, LossDelay = 10, DrainDelay = 30, PassDelay = 60, MaxPartyEdge = 3, MaxSameSkill = 2;
	float AdvancePct = 0.2f;
	TArray<float> EdgeDamage = { 1.f };   // enemy damage per hit with 1, 2, 3... Edge; the last value covers the rest
	float EmpowerMult = 2.f;             // Empower: the next attack's damage
	float EmpowerMaxHP = 0.25f;          // ...plus this share of a party member's Max HP, so levels alone can't shrug it off
	float RepelMaxHP = 0.25f;            // Repel: extra damage to a party member who attacks into it
	int32 PushLimit = 60, PushLimitBoss = 40;   // total pushback between two of a unit's turns
	float LevelStep = 0.02f, LevelMax = 1.5f;   // extra damage taken per level below the attacker; nobody deals less
	int32 LevelCapBoss = 10;                    // being above an elite or boss counts for at most this many levels
	float PassiveCap = 0.4f;                    // most extra damage from passive skills
	FVector2f EnemyCurve = FVector2f(12.f, 188.f); // enemies scale like a party member's main stat: its value at level 1 and 99
	float EnemyHPPerLevel = 0.f;                // extra enemy HP per level above their base level, for the party's stronger skills
	int32 LateLevel = 61, LateEdge = 1, LateEdgeBoss = 1;         // elites and bosses gain Edge when the party learns Second Wind
	float LateHP = 1.f;                         // and this much more HP
	float LateDamage = 1.f, LateDamagePerLevel = 0.f;             // and hit this much harder, plus a bit more for every level after that
	float DefendDamage = 0.5f;                  // damage taken while defending
	int32 DefendEdge = 1;                       // flickering Edge next turn if attacked while defending (once per Defend)
	bool bAIBraceEmpower = false;               // careful auto-battle also braces for an empowered enemy, not just for an announced attack
	bool bAICombos = false;                     // test player: sets up its strongest combos (Rally, Overcharge, Provoke + Counter Stance)
	bool bAITurtle = false;                     // test player: defends every other turn, to check that hiding is not the best plan
	float Shake = 1.f;                          // how hard the screen shakes when hits land; 0 = off
	int32 AttuneLevel = 14;                     // Wren can use Attune from this level
	float TwinBlood = 0.4f;                     // Grey and the Demon King: extra Power when Light follows Dark, or Dark follows Light
	int32 ItemsPerBattle = 10;                  // of each kind
	TArray<int32> FightLevels = { 15, 45, 70 }; // the G key and the simulator go through these
	bool bAutoKnowsWeaknesses = true;
	// How the careful auto-battle plays: heal below this HP share, brace when a hit this many times too big is coming, swap when a reserve is this much better.
	float AIHealAt = 0.6f, AIItemAt = 0.4f, AIBrace = 1.3f, AISwap = 1.6f, AICurious = 0.f;
};

struct FCombatDatabase
{
	FTuning Tuning;
	TMap<FString, FSkillDef> Skills;
	TMap<FString, FUnitDef> Units;
	TArray<FItemDef> Items;
	TArray<FEncounterDef> Encounters;

	/** Reads combat.json. Returns false and fills OutError if the file is missing or broken. */
	bool Load(const FString& Path, FString& OutError);
	const FSkillDef* Skill(const FString& Id) const { return Skills.Find(Id); }
	/** The unit at a given level: stats, skills learned so far, passives. */
	FUnitDef AtLevel(const FUnitDef& Base, int32 Level) const;
	static FString DefaultPath();
};
