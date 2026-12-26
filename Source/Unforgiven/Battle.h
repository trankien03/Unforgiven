#pragma once

#include "CombatTypes.h"

/** A running status on a unit. */
struct FStatusState
{
	int32 Turns = 0;     // -1 = until used up or cured
	int32 Stacks = 1;
	float Value = 0.f;   // caster's Magic (Burn, Poison), Strength (Bleed), or shield size (Ward)
};

/** One fighter in battle (party member or enemy). */
struct FCombatant
{
	const FUnitDef* Def = nullptr;   // this unit at its level (owned by the battle)
	int32 Level = 1;
	float Pushed = 0.f;           // pushback taken since its last turn
	bool bAttacked = false;       // First Strike
	bool bGrudge = false;         // Grudge: took a big hit, next attack is stronger
	bool bGrimUsed = false;       // Grim Resolve: once per battle
	bool bStandUsed = false;      // Standing Ground: once per battle
	bool bFreeItemUsed = false;   // Sleight of Hand
	bool bFreeAttuneUsed = false; // Open Heart
	bool bFreeHPUsed = false;     // Free Offering
	int32 Blocks = 0;             // attacks blocked this battle (Retribution)
	int32 LateDelay = 0;          // extra wait after its next turn (Borrowed Time)
	int32 Attuned = 0;            // Wren: which Heartflame's affinities she has
	TMap<FString, int32> FinalUses; // final skills used this battle
	FString DisplayName;
	bool bEnemy = false;
	bool bReserve = false;
	int32 HP = 0, MaxHP = 1, SP = 0, MaxSP = 0, Focus = 0, Kindle = 0, Guard = 0, MaxGuard = 0;
	double NextAt = 0.0;          // time of this unit's next turn on the timeline
	bool bBroken = false;
	int32 CoveredBy = INDEX_NONE; // a unit taking hits for this one (Cover)
	bool bPassed = false;         // holds one flickering Edge passed by an ally
	int32 NextFlicker = 0;       // flickering Edge for the next turn (attacked while defending)
	int32 NextEdge = 0;          // extra solid Edge for the next turn (Riposte, Blood Price)
	bool bHadTurn = false;        // for passives that only count on the first turn
	FString Charging;             // boss: the telegraphed skill it will use next turn
	TMap<EStatus, FStatusState> Statuses;
	TMap<EStatus, int32> ControlImmune;  // control effect -> turns of immunity left
	TSet<EDmg> Known;             // affinities the player has seen
	int32 Phase = INDEX_NONE;     // which of Def->Phases it is in
	int32 Stance = 0;
	TMap<int32, TSet<EDmg>> KnownBefore;   // what the player knew about its other shapes
	TArray<FString> Read;         // the last moves used on it (Halden)
	EDmg LastBlood = EDmg::None;  // Light or Dark, whichever it used last (Grey, the Demon King)

	const FPhaseDef* PhaseDef() const { return Def && Def->Phases.IsValidIndex(Phase) ? &Def->Phases[Phase] : nullptr; }
	const TArray<FStanceDef>& Stances() const { return PhaseDef() && PhaseDef()->Stances.Num() > 0 ? PhaseDef()->Stances : Def->Stances; }
	const TArray<FString>& Skills() const { return PhaseDef() && PhaseDef()->Skills.Num() > 0 ? PhaseDef()->Skills : Def->Skills; }
	const TArray<float>& SkillWeights() const { return PhaseDef() && PhaseDef()->Skills.Num() > 0 ? PhaseDef()->SkillWeights : Def->SkillWeights; }
	int32 ReadMoves() const { return PhaseDef() && PhaseDef()->ReadMoves >= 0 ? PhaseDef()->ReadMoves : Def->ReadMoves; }
	/** The affinities that count now: Wren's Heartflame, a boss's stance, its phase, or its own. A phase without affinities of its own replaces no stances. */
	const TMap<EDmg, float>& AffinityMap() const
	{
		if (Def->Flames.IsValidIndex(Attuned) && Def->Flames[Attuned].Affinity.Num() > 0) { return Def->Flames[Attuned].Affinity; }
		const FPhaseDef* Now = PhaseDef();
		if (Now && Now->Stances.Num() == 0 && Now->Affinity.Num() > 0) { return Now->Affinity; }
		return Stances().IsValidIndex(Stance) ? Stances()[Stance].Affinity : Def->Affinity;
	}
	bool Alive() const { return HP > 0; }
	bool Active() const { return Alive() && !bReserve; }
	bool Has(EStatus Status) const { return Statuses.Contains(Status); }
	int32 StacksOf(EStatus Status) const { const FStatusState* Found = Statuses.Find(Status); return Found ? Found->Stacks : 0; }
	float AffinityOf(EDmg Type) const
	{
		if (!Def) { return 1.f; }
		const float* Found = AffinityMap().Find(Type);
		const float Base = Found ? *Found : 1.f;
		return Base < 0.01f && Has(EStatus::Unraveled) ? 1.f : Base;   // Unravel: block, drain and repel count as normal
	}
	bool CanPoise() const { return Def && (!bEnemy || Def->bElite || Def->bBoss); }
};

enum class EBattleResult : uint8 { Ongoing, Victory, Defeat, Fled };
enum class EActionType : uint8 { Attack, Skill, Defend, Pass, Item, Swap, Flee, Wait, Attune };

/** What an action did to the attacker's Edge. Later = worse, except Bonus. */
enum class EEdgeResult : uint8 { Normal, Bonus, Miss, Block, Drain, Repel };

struct FActionChoice
{
	EActionType Type = EActionType::Attack;
	FString SkillId;
	int32 Item = INDEX_NONE;
	int32 Target = INDEX_NONE;
	int32 SwapWith = INDEX_NONE;
	int32 Attune = INDEX_NONE;   // which of the unit's Heartflames
};

/** Floating text the screen shows over a unit (damage numbers, MISS, SURGE...). */
struct FPopup
{
	int32 Unit = INDEX_NONE;
	FString Text;
	FLinearColor Color = FLinearColor::White;
	float Shake = 0.f;           // 0 to 1: how hard the unit shakes
	bool bShakeScreen = false;   // heavy moments shake everything
};

/** Something to draw over a unit. Only for show: the battle rules never read it. */
enum class EFxKind : uint8 { Hit, Heal, Buff, Debuff, Guard };
struct FFx
{
	int32 Unit = INDEX_NONE;
	EFxKind Kind = EFxKind::Hit;
	EDmg Type = EDmg::None;
	ETier Tier = ETier::Normal;
	FString Skill;   // the skill it belongs to; empty for poison, items and so on
};

/** One line of a skill card: "Hits" + "3, plus up to 2 more". */
struct FSkillLine
{
	enum class EMood : uint8 { Plain, Good, Bad };   // Good = a buff or healing, Bad = a bad status
	FString Label, Text;
	EMood Mood = EMood::Plain;
};

struct FBattleStats
{
	int32 Repels = 0, Items = 0;
	int32 Turns = 0, Bonus = 0, EnemyBonus = 0, Lost = 0, EnemyLost = 0, Passes = 0, EnemyTurns = 0, EnemyActions = 0, Poises = 0, PoiseCrits = 0, Breaks = 0, Dodges = 0, WeaknessHits = 0, PartyKOs = 0;
};

/**
 * The battle rules: timeline turns, Edge, actions, damage, affinities, Poise, Guard and Break, statuses, enemy AI.
 * No drawing or input here, so the same code runs the playable screen and the headless simulator.
 */
class FBattle
{
public:
	/** FightLevel 0 = the encounter's own level. PartyOffset = how far the party is above (or below) the enemies. */
	void Start(const FCombatDatabase& InDb, const FEncounterDef& Encounter, int32 Seed, int32 FightLevel = 0, int32 PartyOffset = 0);

	/** Starts the next turn. Afterwards either bAwaitingInput is true (a party member waits for orders) or one action has resolved. */
	void Advance();

	/** Carries out the current party member's choice. */
	void Submit(const FActionChoice& Choice);

	/** Picks an action: enemies always, party members in auto-battle. */
	FActionChoice ChooseAI(int32 Actor);

	// ---- Questions the screen asks
	bool CanUseSkill(int32 Actor, const FSkillDef& Skill, FString* OutWhy = nullptr) const;
	TArray<int32> TargetsFor(int32 Actor, ETarget Mode) const;
	TArray<int32> PredictTimeline(int32 Count, int32 PreviewDelay) const;
	int32 ActionDelay(const FActionChoice& Choice) const;
	int32 PreviewTurnDelay(int32 ActionDelay) const;   // the whole turn's delay if this action is the last one
	int32 EdgeFor(int32 Index) const;                 // solid Edge this unit starts its next turn with
	int32 NextAlly(int32 Actor) const;                 // who a passed Edge would go to
	bool CanPass(int32 Actor) const;
	TArray<int32> AttuneOptions(int32 Actor) const;    // Heartflames Wren can switch to now; empty for everyone else
	float PowerOf(int32 Actor, const FSkillDef& Skill) const;   // with Kindle, blocks and low HP counted in
	/** Has a mind-reading boss just seen this move? Then it blocks it. Bursts and Primordial can't be read. */
	bool IsRead(int32 Actor, int32 Target, const FSkillDef& Skill, EDmg Type) const;
	FString MoveKey(int32 Actor, const FSkillDef& Skill) const;
	int32 Helpers(int32 Index) const;                  // how many of a boss's helpers are still up
	float HitChance(int32 Actor, int32 Target, EDmg Type) const;
	float CritChance(int32 Actor, EDmg Type, const FSkillDef* Skill = nullptr) const;
	/** Damage multiplier for the level difference between two units. */
	float LevelFactor(const FCombatant& Attacker, const FCombatant& Victim) const;
	int32 SPCost(int32 Actor, const FSkillDef& Skill) const;
	/** "WEAK: +1 flickering   Hit 81%   ~120" - what the player should know before committing. */
	FString DescribeAttack(int32 Actor, const FSkillDef& Skill, int32 Target) const;
	/** Everything a skill does, written from its real data: who, power, hits, statuses, extras. With a target, chances count its resistance. */
	TArray<FSkillLine> SkillLines(int32 Actor, const FSkillDef& Skill, int32 Target = INDEX_NONE) const;
	/** "Heavy Ice damage", "Buff", "Healing"... */
	static FString SkillKind(const FSkillDef& Skill);
	/** "All enemies, 2 hits (up to 5)" */
	static FString SkillReach(const FSkillDef& Skill);
	/** Checks the Edge rules on real data. Returns the number of failures. */
	static int32 RulesTest(const FCombatDatabase& InDb, TArray<FString>& Out);
	float EvadeOf(const FCombatant& Unit) const;
	float CritOf(const FCombatant& Unit) const;
	float SpeedOf(const FCombatant& Unit) const;
	FSkillDef BasicAttack(int32 Actor) const;
	bool IsPartyTurn() const { return Units.IsValidIndex(Current) && !Units[Current].bEnemy; }

	const FCombatDatabase* Db = nullptr;
	TArray<FCombatant> Units;
	int32 EnemyLevel = 1, PartyLevel = 1;
	TArray<int32> ItemCounts;
	int32 Current = INDEX_NONE;
	bool bAwaitingInput = false;
	bool bAutoParty = false;
	int32 Solid = 0;             // the acting unit's Edge
	int32 Flicker = 0;
	bool bSwapped = false;       // Swap is free, but only once per turn
	EBattleResult Result = EBattleResult::Ongoing;
	FString EncounterName;
	TArray<FString> Log;
	TArray<FPopup> Popups;
	TArray<FFx> Fx;
	int32 LastActor = INDEX_NONE;   // who used the last skill or attack
	/** The last skill or attack, only for show: the screen plays an animation each time Count goes up. */
	struct FLastAct
	{
		int32 Count = 0;
		FString Id, Name;
		EDmg Type = EDmg::None;
		bool bWeapon = false;   // swings a weapon; everything else is cast
		bool bBig = false;      // a Burst, a final skill or a telegraphed attack: gets the big picture band
	} LastAct;
	FBattleStats Stats;

private:
	struct FHitOutcome
	{
		bool bLanded = false;
		bool bBonus = false;     // weakness or crit that can earn a Edge
		bool bWeak = false;
		bool bBlock = false;
		bool bDrain = false;
		bool bRepel = false;
		int32 Damage = 0;
		int32 Target = INDEX_NONE;   // who was really hit (Cover can change it)
	};

	void Decide();
	void SetShape(int32 Index, int32 NewPhase, int32 NewStance);
	void CheckPhase(int32 Index);
	void AddFx(int32 Unit, EFxKind Kind, EDmg Type = EDmg::None, ETier Tier = ETier::Normal);
	FString ShowSkill;   // the skill being used now, for AddFx
	void Execute(const FActionChoice& Choice);
	EEdgeResult ExecuteSkill(int32 Actor, const FSkillDef& Skill, int32 Target, bool bIsAttack);
	EEdgeResult DoDamage(int32 Actor, const FSkillDef& Skill, const TArray<int32>& Targets);
	FHitOutcome ResolveHit(int32 Actor, int32 Target, const FSkillDef& Skill, float Power, bool bPoiseCrit);
	void Heal(int32 Caster, int32 Target, const FSkillDef& Skill);
	float StatusChance(int32 Caster, int32 Target, const FStatusApply& Apply) const;
	int32 ExtraHits(int32 Actor, const FSkillDef& Skill) const;
	FString StatusText(int32 Caster, const FStatusApply& Apply) const;
	bool TryApplyStatus(int32 Caster, int32 Target, const FStatusApply& Apply);
	void RemoveBadStatuses(int32 Target);
	void TryPoise(int32 Unit);
	void RemoveGuard(int32 Target, int32 Shields);
	void TickStartOfTurn(int32 Unit);
	void EndTurn(int32 Unit, int32 BaseDelay);
	void SpendEdge(EEdgeResult Outcome, bool bCanEarn);
	void LoseEdge(int32 Count);
	void FinishTurn(float DelayMult = 1.f);
	void Settle();
	void AdvanceUnit(int32 Index);
	void PushBack(int32 Index, float Amount);
	void CheckGrimResolve(int32 Index);
	float PassiveDamage(const FCombatant& Attacker, const FCombatant& Victim, EDmg Type) const;
	float StatusResistOf(const FCombatant& Unit) const;
	bool ChooseItem(int32 Actor, FActionChoice& OutChoice) const;
	bool ChooseSetup(int32 Actor, const FActionChoice& Best, FActionChoice& OutChoice) const;
	float RawDamage(int32 Actor, int32 Target, const FSkillDef& Skill, EDmg Type, float Power, bool bIgnoreDefense = false) const;
	EDmg TypeOf(int32 Actor, int32 Target, const FSkillDef& Skill) const;
	float ThreatTo(int32 Index) const;
	bool WouldBreakThreat(int32 Actor, const FActionChoice& Choice) const;
	float ScoreAttack(int32 Actor, const FSkillDef& Skill, bool bSolid, int32& OutTarget) const;
	float BestAttack(int32 Actor, bool bSolid, FActionChoice& OutChoice) const;
	double EffectiveDelay(const FCombatant& Unit, int32 BaseDelay) const;
	void UseItem(int32 Actor, int32 ItemIndex, int32 Target);
	void Damage(int32 Target, int32 Amount, const FLinearColor& Color, const FString& Prefix, bool bHit = true);
	float PactBonus(const FCombatant& Unit, int32 HP) const;
	bool CheckEnd();
	int32 PickWeighted(const TArray<int32>& Options, const TArray<float>& Weights);
	int32 BestTarget(int32 Actor, const FSkillDef& Skill, const TArray<int32>& Options, float* OutScore = nullptr);
	void AddLog(const FString& Line);
	void AddPopup(int32 Unit, const FString& Text, const FLinearColor& Color, float Shake = 0.f, bool bShakeScreen = false);

	TArray<TSharedPtr<FUnitDef>> OwnDefs;
	FRandomStream Rng;
	double Now = 0.0;
	bool bTurnActive = false;    // the current unit still has Edge
	bool bRogue = false;         // confused or charmed: one action, then the turn ends
	bool bFocusGained = false;   // Attack and Defend give Focus once per turn
	int32 TurnDelay = 0;         // 0 until the unit acts, then the one turn delay
	int32 FlickerSpent = 0;
	int32 PenaltyDelay = 0;      // losses the unit could not pay
	TMap<FString, int32> SkillUses;
	bool bInCounter = false;
	bool bOathHit = false;       // the current attack was stopped by Oath of Stone
};
