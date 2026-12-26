#include "Battle.h"

namespace
{
	const FLinearColor ColDamage(1.f, 1.f, 1.f);
	const FLinearColor ColWeak(1.f, 0.6f, 0.15f);
	const FLinearColor ColCrit(1.f, 0.9f, 0.2f);
	const FLinearColor ColHeal(0.4f, 1.f, 0.45f);
	const FLinearColor ColInfo(0.75f, 0.85f, 1.f);
	const FLinearColor ColBad(0.85f, 0.5f, 1.f);
	const FLinearColor ColSurge(1.f, 0.35f, 0.35f);

	float AttackStat(const FUnitDef& Def, EDmg Type)
	{
		switch (Type)
		{
		case EDmg::Slash:  return static_cast<float>(Def.STR);
		case EDmg::Pierce: return static_cast<float>(Def.DEX);
		case EDmg::Blunt:  return (Def.STR + Def.END) * 0.5f;
		default:           return static_cast<float>(Def.MAG);
		}
	}

}

// =============================================================================================
// Setup
// =============================================================================================

void FBattle::Start(const FCombatDatabase& InDb, const FEncounterDef& Encounter, int32 Seed, int32 FightLevel, int32 PartyOffset)
{
	Db = &InDb;
	Rng.Initialize(Seed);
	Units.Reset();
	OwnDefs.Reset();
	EnemyLevel = FMath::Clamp(FightLevel > 0 && !Encounter.bStory ? FightLevel : Encounter.Level, 1, Combat::MaxLevel);
	PartyLevel = FMath::Clamp(EnemyLevel + PartyOffset, 1, Combat::MaxLevel);
	Log.Reset();
	Popups.Reset();
	Fx.Reset();
	LastActor = INDEX_NONE;
	Stats = FBattleStats();
	Result = EBattleResult::Ongoing;
	EncounterName = Encounter.Name;
	Current = INDEX_NONE;
	Now = 0.0;
	bAwaitingInput = bTurnActive = bRogue = bFocusGained = bSwapped = bInCounter = false;
	Solid = Flicker = TurnDelay = FlickerSpent = PenaltyDelay = 0;
	SkillUses.Reset();

	auto AddUnit = [this](const FString& Id, bool bEnemy, bool bReserve)
	{
		const FUnitDef* Base = Db->Units.Find(Id);
		if (!Base)
		{
			return;
		}
		const FUnitDef* Def = OwnDefs.Add_GetRef(MakeShared<FUnitDef>(Db->AtLevel(*Base, bEnemy ? EnemyLevel : PartyLevel))).Get();
		FCombatant& Unit = Units.AddDefaulted_GetRef();
		Unit.Def = Def;
		Unit.Level = Def->Level;
		Unit.DisplayName = Def->Name;
		Unit.bEnemy = bEnemy;
		Unit.bReserve = bReserve;
		Unit.MaxHP = bEnemy ? Def->BaseHP : Def->BaseHP + 12 * Def->END + 4 * Def->STR;
		Unit.HP = Unit.MaxHP;
		Unit.MaxSP = Def->MaxSP;
		Unit.SP = Unit.MaxSP;
		Unit.MaxGuard = Unit.Guard = Def->Guard;
		if (!bEnemy)
		{
			for (int32 Type = 0; Type < Combat::NumAffinityTypes; ++Type)
			{
				Unit.Known.Add(static_cast<EDmg>(Type));   // the player knows their own team
			}
			if (Def->HasMod(TEXT("p_veil"))) { Unit.Statuses.Add(EStatus::Veil).Turns = -1; }
			Unit.Focus = FMath::Min(Db->Tuning.MaxFocus, static_cast<int32>(Def->Mod(TEXT("p_focus"))));   // Calm Heart
		}
	};

	for (const FString& Id : Encounter.Party)   { AddUnit(Id, false, false); }
	for (const FString& Id : Encounter.Guests)  { AddUnit(Id, false, false); }
	for (const FString& Id : Encounter.Reserve) { AddUnit(Id, false, true); }
	for (const FString& Id : Encounter.Enemies) { AddUnit(Id, true, false); }

	// Same enemy twice -> "Bramble Wolf A", "Bramble Wolf B".
	for (int32 i = 0; i < Units.Num(); ++i)
	{
		int32 Same = 0;
		for (const FCombatant& Other : Units)
		{
			Same += (Other.bEnemy && Other.Def->Id == Units[i].Def->Id) ? 1 : 0;
		}
		if (Units[i].bEnemy && Same > 1)
		{
			int32 Letter = 0;
			for (int32 j = 0; j < i; ++j)
			{
				Letter += (Units[j].Def->Id == Units[i].Def->Id) ? 1 : 0;
			}
			Units[i].DisplayName += FString::Printf(TEXT(" %c"), TCHAR('A' + Letter));
		}
	}

	// Cold Reading: one unknown affinity of every enemy, the interesting ones first.
	if (Units.ContainsByPredicate([](const FCombatant& Unit) { return !Unit.bEnemy && !Unit.bReserve && Unit.Def->HasMod(TEXT("p_reveal")); }))
	{
		for (FCombatant& Unit : Units)
		{
			TArray<EDmg> Special, Plain;
			for (int32 Type = 0; Unit.bEnemy && Type < Combat::NumAffinityTypes; ++Type)
			{
				(FMath::IsNearlyEqual(Unit.AffinityOf(static_cast<EDmg>(Type)), 1.f) ? Plain : Special).Add(static_cast<EDmg>(Type));
			}
			const TArray<EDmg>& From = Special.Num() > 0 ? Special : Plain;
			if (From.Num() > 0) { Unit.Known.Add(From[Rng.RandRange(0, From.Num() - 1)]); }
		}
	}

	// Everyone starts half a turn in, so faster units act first.
	for (FCombatant& Unit : Units)
	{
		Unit.NextAt = 50.0 * 100.0 / SpeedOf(Unit) + Rng.FRandRange(0.f, 3.f);
	}

	ItemCounts.Reset();
	for (const FItemDef& Item : Db->Items)
	{
		ItemCounts.Add(FMath::Min(Item.Count, Db->Tuning.ItemsPerBattle));
	}
	AddLog(FString::Printf(TEXT("Battle: %s, Lv %d (party Lv %d)"), *Encounter.Name, EnemyLevel, PartyLevel));
}

// =============================================================================================
// Turn flow
// =============================================================================================

void FBattle::Advance()
{
	if (Result != EBattleResult::Ongoing)
	{
		return;
	}
	bAwaitingInput = false;

	// Edge left: the same unit acts again, with no start-of-turn effects.
	if (bTurnActive && Units.IsValidIndex(Current) && Units[Current].Active() && Solid + Flicker > 0)
	{
		Decide();
		return;
	}
	bTurnActive = false;

	int32 Next = INDEX_NONE;
	for (int32 i = 0; i < Units.Num(); ++i)
	{
		if (!Units[i].Active())
		{
			continue;
		}
		if (Next == INDEX_NONE || Units[i].NextAt < Units[Next].NextAt
			|| (FMath::IsNearlyEqual(Units[i].NextAt, Units[Next].NextAt) && SpeedOf(Units[i]) > SpeedOf(Units[Next])))
		{
			Next = i;
		}
	}
	if (Next == INDEX_NONE)
	{
		CheckEnd();
		return;
	}

	Current = Next;
	Now = FMath::Max(Now, Units[Current].NextAt);
	Solid = Flicker = TurnDelay = FlickerSpent = PenaltyDelay = 0;
	bRogue = bFocusGained = bSwapped = false;
	SkillUses.Reset();
	++Stats.Turns;

	FCombatant& Unit = Units[Current];
	Unit.Statuses.Remove(EStatus::Defending);
	Unit.Pushed = 0.f;   // the pushback limit counts between two turns
	if (Unit.Stances().Num() > 1 && Unit.bHadTurn && !Unit.bBroken)
	{
		SetShape(Current, Unit.Phase, (Unit.Stance + 1) % Unit.Stances().Num());
		AddLog(FString::Printf(TEXT("%s changes shape: %s."), *Unit.DisplayName, *Unit.Stances()[Unit.Stance].Name));
		AddPopup(Current, Unit.Stances()[Unit.Stance].Name.ToUpper(), ColInfo);
	}
	TickStartOfTurn(Current);
	if (CheckEnd() || !Unit.Alive())
	{
		return;
	}

	if (Unit.bBroken)
	{
		Unit.bBroken = false;
		Unit.Guard = FMath::Max(1, Unit.MaxGuard - (Unit.Has(EStatus::Brittle) ? 1 : 0));
		AddLog(FString::Printf(TEXT("%s recovers from Break and loses this turn."), *Unit.DisplayName));
		EndTurn(Current, Db->Tuning.TurnDelay);
		return;
	}
	if (Unit.Has(EStatus::Sleep))
	{
		AddLog(FString::Printf(TEXT("%s is asleep."), *Unit.DisplayName));
		AddPopup(Current, TEXT("Zzz"), ColInfo);
		EndTurn(Current, Db->Tuning.TurnDelay);
		return;
	}
	if (Unit.Has(EStatus::Fear) && Rng.FRand() < 0.25f)
	{
		AddLog(FString::Printf(TEXT("%s is frozen by fear."), *Unit.DisplayName));
		EndTurn(Current, Db->Tuning.TurnDelay);
		return;
	}

	// The turn really starts: hand out Edge.
	Solid = EdgeFor(Current);
	Flicker = (Unit.bPassed ? 1 : 0) + Unit.NextFlicker;
	Unit.NextFlicker = 0;
	Unit.bPassed = false;
	Unit.NextEdge = 0;
	Unit.bHadTurn = true;
	bTurnActive = true;
	Stats.EnemyTurns += Unit.bEnemy ? 1 : 0;

	if (!Unit.Charging.IsEmpty())
	{
		FActionChoice Charged;
		Charged.Type = EActionType::Skill;
		Charged.SkillId = Unit.Charging;
		Unit.Charging.Empty();
		Execute(Charged);
		return;
	}

	// Confusion and Charm: sometimes the unit ignores orders.
	if (Unit.Has(EStatus::Confusion) || Unit.Has(EStatus::Charm))
	{
		const bool bCharm = Unit.Has(EStatus::Charm);
		const float Roll = Rng.FRand();
		const float NothingChance = bCharm ? 0.25f : 0.3f;
		const float RogueChance = bCharm ? 0.65f : 0.6f;
		if (Roll < NothingChance)
		{
			AddLog(FString::Printf(TEXT("%s is %s and does nothing."), *Unit.DisplayName, bCharm ? TEXT("charmed") : TEXT("confused")));
			EndTurn(Current, Db->Tuning.TurnDelay);
			return;
		}
		if (Roll < RogueChance)
		{
			// Confused: anyone at random. Charmed: one of its own allies.
			TArray<int32> Options;
			for (int32 i = 0; i < Units.Num(); ++i)
			{
				const bool bOwnSide = Units[i].bEnemy == Unit.bEnemy;
				if (i != Current && Units[i].Active() && (!bCharm || bOwnSide))
				{
					Options.Add(i);
				}
			}
			if (Options.Num() > 0)
			{
				FActionChoice Rogue;
				Rogue.Type = EActionType::Attack;
				Rogue.Target = Options[Rng.RandRange(0, Options.Num() - 1)];
				AddLog(FString::Printf(TEXT("%s turns on %s!"), *Unit.DisplayName, *Units[Rogue.Target].DisplayName));
				bRogue = true;
				Execute(Rogue);
				return;
			}
		}
	}
	Decide();
}

void FBattle::Decide()
{
	if (!Units[Current].bEnemy && !Units[Current].Def->bGuest && !bAutoParty)
	{
		bAwaitingInput = true;
		return;
	}
	Execute(ChooseAI(Current));
}

void FBattle::Submit(const FActionChoice& Choice)
{
	if (!bAwaitingInput || Result != EBattleResult::Ongoing)
	{
		return;
	}
	bAwaitingInput = false;
	Execute(Choice);
}

void FBattle::Execute(const FActionChoice& Choice)
{
	const int32 Actor = Current;
	FCombatant& Unit = Units[Actor];
	Stats.EnemyActions += Unit.bEnemy ? 1 : 0;

	// Bleed: loses HP each time it acts. More Edge = more bleeding.
	const FStatusState* Bleed = Unit.Statuses.Find(EStatus::Bleed);
	if (Bleed && Choice.Type != EActionType::Pass && Choice.Type != EActionType::Swap && Choice.Type != EActionType::Defend)
	{
		const float Loss = Unit.bEnemy ? 0.01f * Unit.MaxHP + 0.15f * Bleed->Value : 0.03f * Unit.MaxHP;
		Damage(Actor, FMath::Max(1, FMath::RoundToInt(Loss)), ColBad, TEXT("Bleed "), false);
		if (!Unit.Alive())
		{
			FinishTurn();
			CheckEnd();
			return;
		}
	}

	switch (Choice.Type)
	{
	case EActionType::Wait:
		if (!Choice.SkillId.IsEmpty())
		{
			// Boss telegraph: announcing costs one Edge now, the attack opens its next turn.
			Unit.Charging = Choice.SkillId;
			const FSkillDef* Charged = Db->Skill(Choice.SkillId);
			AddLog(FString::Printf(TEXT("%s gathers power for %s!"), *Unit.DisplayName, Charged ? *Charged->Name : *Choice.SkillId));
			AddPopup(Actor, TEXT("CHARGING"), ColSurge);
			SpendEdge(EEdgeResult::Normal, false);
		}
		else
		{
			AddLog(FString::Printf(TEXT("%s waits."), *Unit.DisplayName));
			SpendEdge(EEdgeResult::Normal, false);
		}
		Settle();
		return;

	case EActionType::Defend:
	{
		FStatusState Defending;
		Defending.Turns = -1;   // removed at the start of its next turn
		Unit.Statuses.Add(EStatus::Defending, Defending);
		if (!bFocusGained)
		{
			Unit.Focus = FMath::Min(Db->Tuning.MaxFocus, Unit.Focus + 1);
		}
		AddLog(FString::Printf(TEXT("%s defends."), *Unit.DisplayName));
		AddPopup(Actor, TEXT("DEFEND"), ColInfo);
		Solid = Flicker = 0;
		TurnDelay = Db->Tuning.TurnDelay;
		FinishTurn(Db->Tuning.DefendDelay / 100.f);
		return;
	}

	case EActionType::Pass:
		if (CanPass(Actor))
		{
			const int32 Ally = NextAlly(Actor);
			Units[Ally].bPassed = true;
			++Stats.Passes;
			AddLog(FString::Printf(TEXT("%s passes an Edge to %s."), *Unit.DisplayName, *Units[Ally].DisplayName));
			AddPopup(Ally, TEXT("+1 FLICKERING"), ColCrit);
		}
		Solid = Flicker = 0;
		TurnDelay = TurnDelay > 0 ? TurnDelay : Db->Tuning.PassDelay;
		FinishTurn();
		return;

	case EActionType::Flee:
	{
		bool bBossFight = false;
		for (const FCombatant& Other : Units)
		{
			bBossFight |= Other.bEnemy && Other.Def->bBoss && Other.Alive();
		}
		if (bBossFight)
		{
			AddLog(TEXT("You can't run from this fight!"));
			return;   // costs nothing
		}
		if (Rng.FRand() < Db->Tuning.FleeChance)
		{
			AddLog(TEXT("The party got away."));
			Result = EBattleResult::Fled;
			return;
		}
		AddLog(TEXT("Couldn't get away!"));
		Solid = Flicker = 0;
		TurnDelay = Db->Tuning.TurnDelay;
		FinishTurn();
		return;
	}

	case EActionType::Swap:
		if (!bSwapped && Units.IsValidIndex(Choice.SwapWith) && Units[Choice.SwapWith].bReserve && Units[Choice.SwapWith].Alive())
		{
			// Free: the reserve member uses the Edge that are left.
			FCombatant& Incoming = Units[Choice.SwapWith];
			Unit.bReserve = true;
			Incoming.bReserve = false;
			Incoming.NextAt = Now;
			Incoming.bHadTurn = true;
			Incoming.bPassed = false;
			Current = Choice.SwapWith;
			bSwapped = true;
			AddLog(FString::Printf(TEXT("%s swaps in for %s."), *Incoming.DisplayName, *Unit.DisplayName));
			AddPopup(Current, TEXT("SWAP IN"), ColInfo);
		}
		return;

	case EActionType::Item:
	{
		const bool bFree = Unit.Def->HasMod(TEXT("p_freeitem")) && !Unit.bFreeItemUsed;   // Sleight of Hand
		Unit.bFreeItemUsed = true;
		UseItem(Actor, Choice.Item, Choice.Target);
		if (!bFree) { SpendEdge(EEdgeResult::Normal, false); }
		Settle();
		return;
	}

	case EActionType::Attune:
	{
		if (!AttuneOptions(Actor).Contains(Choice.Attune))
		{
			return;   // costs nothing
		}
		const bool bFree = Unit.Def->HasMod(TEXT("p_freeattune")) && !Unit.bFreeAttuneUsed;   // Open Heart
		Unit.bFreeAttuneUsed = true;
		Unit.Attuned = Choice.Attune;
		AddLog(FString::Printf(TEXT("%s attunes to %s."), *Unit.DisplayName, *Unit.Def->Flames[Choice.Attune].Name));
		AddPopup(Actor, TEXT("ATTUNED"), ColInfo);
		if (!bFree) { SpendEdge(EEdgeResult::Normal, false); }
		Settle();
		return;
	}

	case EActionType::Attack:
	case EActionType::Skill:
	{
		const FSkillDef* Found = Choice.Type == EActionType::Skill ? Db->Skill(Choice.SkillId) : nullptr;
		const FSkillDef Skill = Found ? *Found : BasicAttack(Actor);
		++SkillUses.FindOrAdd(Skill.Id);
		const EEdgeResult Outcome = ExecuteSkill(Actor, Skill, Choice.Target, Found == nullptr);
		SpendEdge(Outcome, !Skill.bBurst);
		if (Skill.Has(TEXT("flicker")))
		{
			Flicker += static_cast<int32>(Skill.Value(TEXT("flicker"), 1.f));   // Time Thief
			AddPopup(Actor, TEXT("+FLICKERING"), ColCrit);
		}
		if (Skill.Has(TEXT("endturn"))) { Solid = Flicker = 0; }   // the Demon King holds back
		Settle();
		return;
	}
	}
}

// =============================================================================================
// Edge
// =============================================================================================

int32 FBattle::EdgeFor(int32 Index) const
{
	const FCombatant& Unit = Units[Index];
	int32 Count = Unit.Def->Edge + Unit.NextEdge;
	Count += Unit.Def->HasPassive(TEXT("second_wind")) ? 1 : 0;
	Count += Unit.Def->HasPassive(TEXT("head_start")) && !Unit.bHadTurn ? 1 : 0;
	Count += Unit.HP * 2 < Unit.MaxHP ? Unit.Def->Phase2Edge : 0;
	for (int32 i = 0; i <= Unit.Phase && i < Unit.Def->Phases.Num(); ++i) { Count += Unit.Def->Phases[i].Edge; }
	Count += Unit.Def->EdgePerAlly > 0 ? Unit.Def->EdgePerAlly * Helpers(Index) : 0;
	return Unit.bEnemy ? Count : FMath::Min(Count, Db->Tuning.MaxPartyEdge);
}

/** Every action spends one Edge, solid ones first. Then its result earns or burns more. */
void FBattle::SpendEdge(EEdgeResult Outcome, bool bCanEarn)
{
	const FString Name = Units[Current].DisplayName;
	const bool bEnemy = Units[Current].bEnemy;
	const bool bSolid = Solid > 0;
	if (bSolid)
	{
		--Solid;
	}
	else
	{
		--Flicker;
		++FlickerSpent;
	}
	TurnDelay = Db->Tuning.TurnDelay;   // one delay per turn, whatever the moves were

	switch (Outcome)
	{
	case EEdgeResult::Bonus:
		if (bSolid && bCanEarn)   // a flickering Edge never earns another
		{
			++Flicker;
			++(bEnemy ? Stats.EnemyBonus : Stats.Bonus);
			AddLog(FString::Printf(TEXT("EDGE! %s gains a flickering Edge."), *Name));
			AddPopup(Current, TEXT("EDGE +1"), ColSurge);
		}
		break;
	case EEdgeResult::Miss:
		AddLog(FString::Printf(TEXT("Dodged: %s loses 1 more Edge."), *Name));
		LoseEdge(1);
		break;
	case EEdgeResult::Block:
		AddLog(FString::Printf(TEXT("Blocked: %s loses 2 more Edge."), *Name));
		LoseEdge(2);
		break;
	case EEdgeResult::Drain:
		AddLog(FString::Printf(TEXT("Drained: %s loses every Edge."), *Name));
		LoseEdge(Solid + Flicker);
		PenaltyDelay += Db->Tuning.DrainDelay;
		break;
	case EEdgeResult::Repel:
		AddLog(FString::Printf(TEXT("Repelled: %s loses every Edge and takes the hit."), *Name));
		LoseEdge(Solid + Flicker);
		PenaltyDelay += Db->Tuning.DrainDelay;
		break;
	default:
		break;
	}
}

/** Flickering ones go first. Each one the unit can't pay delays its next turn instead. */
void FBattle::LoseEdge(int32 Count)
{
	for (int32 i = 0; i < Count; ++i)
	{
		if (Flicker > 0)       { --Flicker; }
		else if (Solid > 0)  { --Solid; }
		else                 { PenaltyDelay += Db->Tuning.LossDelay; }
	}
	(Units[Current].bEnemy ? Stats.EnemyLost : Stats.Lost) += Count;
}

/** After an action: carry on with what's left, or end the turn. */
void FBattle::Settle()
{
	if (CheckEnd())
	{
		bTurnActive = false;
		return;
	}
	if (bRogue || Solid + Flicker <= 0 || !Units[Current].Alive())
	{
		FinishTurn();
	}
}

void FBattle::FinishTurn(float DelayMult)
{
	const int32 Total = TurnDelay + FlickerSpent * Db->Tuning.FlickerDelay + PenaltyDelay;
	EndTurn(Current, FMath::RoundToInt(FMath::Max(Total, 1) * DelayMult));
}

/** Block, Drain and Repel bring the defender's next turn closer. */
void FBattle::AdvanceUnit(int32 Index)
{
	FCombatant& Unit = Units[Index];
	if (Index != Current && Unit.Active())
	{
		Unit.NextAt = FMath::Max(Now, Unit.NextAt - Db->Tuning.AdvancePct * EffectiveDelay(Unit, Db->Tuning.TurnDelay));
		AddPopup(Index, TEXT("ADVANCE"), ColInfo);
	}
}

/** Pushback effects. Between two of its turns a unit can only be pushed so far, or four Pins would stop a boss for good. */
void FBattle::PushBack(int32 Index, float Amount)
{
	FCombatant& Unit = Units[Index];
	const float Limit = Unit.Def->bBoss ? Db->Tuning.PushLimitBoss : Db->Tuning.PushLimit;
	const float Real = FMath::Clamp(Limit - Unit.Pushed, 0.f, Amount);
	Unit.Pushed += Real;
	Unit.NextAt += Real * 100.0 / SpeedOf(Unit);
	AddPopup(Index, Real > 0.f ? FString::Printf(TEXT("PUSHED %d"), FMath::RoundToInt(Real)) : FString(TEXT("PUSH LIMIT")), ColInfo);
}

int32 FBattle::NextAlly(int32 Actor) const
{
	int32 Best = INDEX_NONE;
	for (int32 i = 0; i < Units.Num(); ++i)
	{
		if (i != Actor && Units[i].bEnemy == Units[Actor].bEnemy && Units[i].Active()
			&& (Best == INDEX_NONE || Units[i].NextAt < Units[Best].NextAt))
		{
			Best = i;
		}
	}
	return Best;
}

bool FBattle::CanPass(int32 Actor) const
{
	const int32 Ally = NextAlly(Actor);
	return !Units[Actor].bEnemy && Ally != INDEX_NONE && !Units[Ally].bPassed;
}

TArray<int32> FBattle::AttuneOptions(int32 Actor) const
{
	TArray<int32> Out;
	const FCombatant& Unit = Units[Actor];
	for (int32 i = 0; !Unit.bEnemy && Unit.Level >= Db->Tuning.AttuneLevel && i < Unit.Def->Flames.Num(); ++i)
	{
		const FFlameStats& Flame = Unit.Def->Flames[i];
		if (i != Unit.Attuned && Flame.Affinity.Num() > 0 && Flame.Unlock <= Unit.Level) { Out.Add(i); }
	}
	return Out;
}

int32 FBattle::PreviewTurnDelay(int32 ActionDelay) const
{
	return FMath::Max(TurnDelay, ActionDelay) + (FlickerSpent + (Solid == 0 ? 1 : 0)) * Db->Tuning.FlickerDelay + PenaltyDelay;
}

void FBattle::EndTurn(int32 UnitIndex, int32 BaseDelay)
{
	FCombatant& Unit = Units[UnitIndex];
	Unit.NextAt = Now + EffectiveDelay(Unit, BaseDelay + Unit.LateDelay);
	Unit.LateDelay = 0;

	// Control immunity counts down, then timed statuses tick.
	TArray<EStatus> Immune;
	Unit.ControlImmune.GetKeys(Immune);
	for (EStatus Status : Immune)
	{
		if (--Unit.ControlImmune[Status] <= 0)
		{
			Unit.ControlImmune.Remove(Status);
		}
	}
	TArray<EStatus> Running;
	Unit.Statuses.GetKeys(Running);
	for (EStatus Status : Running)
	{
		FStatusState& State = Unit.Statuses[Status];
		if (State.Turns > 0 && --State.Turns == 0)
		{
			Unit.Statuses.Remove(Status);
			if (Combat::IsControl(Status))
			{
				Unit.ControlImmune.Add(Status, 2);   // no lock-downs: immune to the same effect for 2 turns
			}
			if (Status == EStatus::Poise)
			{
				AddLog(FString::Printf(TEXT("%s's Poise fades."), *Unit.DisplayName));
			}
		}
	}
	Solid = Flicker = 0;
	bTurnActive = false;
}

double FBattle::EffectiveDelay(const FCombatant& Unit, int32 BaseDelay) const
{
	double Delay = BaseDelay * 100.0 / FMath::Max(1.f, SpeedOf(Unit));
	if (Unit.Has(EStatus::Shock))
	{
		Delay *= 1.5;
	}
	return Delay;
}

int32 FBattle::Helpers(int32 Index) const
{
	int32 Count = 0;
	for (int32 i = 0; i < Units.Num(); ++i)
	{
		Count += i != Index && Units[i].bEnemy == Units[Index].bEnemy && Units[i].Def->bBound && Units[i].Active() ? 1 : 0;
	}
	return Count;
}

/** A new phase or stance: new affinities. What the player learned about each shape is kept for when it comes back. */
void FBattle::SetShape(int32 Index, int32 NewPhase, int32 NewStance)
{
	FCombatant& Unit = Units[Index];
	auto Key = [&Unit]() { return (Unit.Phase + 1) * 100 + Unit.Stance; };
	const TMap<EDmg, float> Old = Unit.AffinityMap();
	Unit.KnownBefore.Add(Key(), Unit.Known);
	Unit.Phase = NewPhase;
	Unit.Stance = NewStance;
	if (const TSet<EDmg>* Seen = Unit.KnownBefore.Find(Key()))
	{
		Unit.Known = *Seen;
		return;
	}
	for (int32 Type = 0; Type < Combat::NumAffinityTypes; ++Type)
	{
		const EDmg Dmg = static_cast<EDmg>(Type);
		const float* Before = Old.Find(Dmg);
		const float* After = Unit.AffinityMap().Find(Dmg);
		if (!FMath::IsNearlyEqual(Before ? *Before : 1.f, After ? *After : 1.f)) { Unit.Known.Remove(Dmg); }
	}
}

void FBattle::CheckPhase(int32 Index)
{
	FCombatant& Unit = Units[Index];
	int32 Next = Unit.Phase;
	while (Unit.Alive() && Unit.Def->Phases.IsValidIndex(Next + 1) && Unit.HP < Unit.Def->Phases[Next + 1].Below * Unit.MaxHP) { ++Next; }
	if (Next == Unit.Phase) { return; }
	SetShape(Index, Next, 0);
	const FPhaseDef& Phase = Unit.Def->Phases[Next];
	AddLog(FString::Printf(TEXT("%s: %s"), *Unit.DisplayName, *Phase.Line));
	AddPopup(Index, Phase.Name.ToUpper(), ColSurge, 1.f, true);
}

FString FBattle::MoveKey(int32 Actor, const FSkillDef& Skill) const
{
	return Skill.Id == TEXT("attack") ? Units[Actor].DisplayName + TEXT("'s Attack") : Skill.Name;
}

bool FBattle::IsRead(int32 Actor, int32 Target, const FSkillDef& Skill, EDmg Type) const
{
	return Units[Target].ReadMoves() > 0 && !Skill.bBurst && Type != EDmg::Primordial && !Units[Target].bBroken && Units[Target].Read.Contains(MoveKey(Actor, Skill));
}

void FBattle::AddFx(int32 Unit, EFxKind Kind, EDmg Type, ETier Tier)
{
	FFx& New = Fx.AddDefaulted_GetRef();
	New.Unit = Unit;
	New.Kind = Kind;
	New.Type = Type;
	New.Tier = Tier;
	New.Skill = ShowSkill;
}

void FBattle::TickStartOfTurn(int32 UnitIndex)
{
	FCombatant& Unit = Units[UnitIndex];

	if (Unit.Def->AllyHeal > 0.f && Helpers(UnitIndex) > 0 && Unit.HP < Unit.MaxHP)
	{
		const int32 Amount = FMath::RoundToInt(Unit.Def->AllyHeal * Helpers(UnitIndex) * Unit.MaxHP);
		Unit.HP = FMath::Min(Unit.MaxHP, Unit.HP + Amount);
		AddPopup(UnitIndex, FString::Printf(TEXT("+%d"), Amount), ColHeal);
		AddFx(UnitIndex, EFxKind::Heal);
	}

	// Cover ends when the coverer's turn comes back.
	for (FCombatant& Other : Units)
	{
		if (Other.CoveredBy == UnitIndex)
		{
			Other.CoveredBy = INDEX_NONE;
		}
	}
	if (Unit.Def->Mechanic == TEXT("kindle"))
	{
		Unit.Kindle = FMath::Min(FMath::Max(3, static_cast<int32>(Unit.Def->Mod(TEXT("p_kindle")))), Unit.Kindle + 1);
	}
	if (!Unit.bBroken)
	{
		Unit.SP = FMath::Min(Unit.MaxSP, Unit.SP + FMath::RoundToInt(Unit.Def->Mod(TEXT("p_spturn")) * Unit.MaxSP));
		Unit.HP = FMath::Min(Unit.MaxHP, Unit.HP + FMath::RoundToInt(Unit.Def->Mod(TEXT("p_hpturn")) * Unit.MaxHP * (Unit.Has(EStatus::Curse) ? 0.5f : 1.f)));
	}
	if (Unit.Has(EStatus::Regen))
	{
		const float Share = Unit.Statuses[EStatus::Regen].Value > 0.f ? Unit.Statuses[EStatus::Regen].Value : 0.05f;
		const float Amount = Share * Unit.MaxHP * (Unit.Has(EStatus::Curse) ? 0.5f : 1.f);
		Unit.HP = FMath::Min(Unit.MaxHP, Unit.HP + FMath::RoundToInt(Amount));
		AddPopup(UnitIndex, FString::Printf(TEXT("+%d"), FMath::RoundToInt(Amount)), ColHeal);
	}
	if (const FStatusState* Burn = Unit.Statuses.Find(EStatus::Burn))
	{
		const float PerStack = Unit.bEnemy ? 0.005f * Unit.MaxHP + 0.2f * Burn->Value : 0.025f * Unit.MaxHP;
		Damage(UnitIndex, FMath::Max(1, FMath::RoundToInt(PerStack * Burn->Stacks)), ColWeak, TEXT("Burn "), false);
	}
	if (Unit.Alive())
	{
		if (const FStatusState* Poison = Unit.Statuses.Find(EStatus::Poison))
		{
			const float PerStack = Unit.bEnemy ? 0.003f * Unit.MaxHP + 0.1f * Poison->Value : 0.01f * Unit.MaxHP;
			Damage(UnitIndex, FMath::Max(1, FMath::RoundToInt(PerStack * Poison->Stacks)), ColBad, TEXT("Poison "), false);
		}
	}
}

bool FBattle::CheckEnd()
{
	if (Result != EBattleResult::Ongoing)
	{
		return true;
	}
	bool bEnemyAlive = false, bActiveAlive = false, bReserveAlive = false;
	for (const FCombatant& Unit : Units)
	{
		bEnemyAlive |= Unit.bEnemy && Unit.Alive() && !Unit.Def->bBound;   // helpers fall with their boss
		bActiveAlive |= !Unit.bEnemy && Unit.Active() && !Unit.Def->bGuest;
		bReserveAlive |= !Unit.bEnemy && Unit.bReserve && Unit.Alive();
	}
	if (!bEnemyAlive)
	{
		Result = EBattleResult::Victory;
		AddLog(TEXT("Victory!"));
		return true;
	}
	if (!bActiveAlive && bReserveAlive)
	{
		// Everyone in front fell: the reserves step in.
		for (FCombatant& Unit : Units)
		{
			if (!Unit.bEnemy && Unit.bReserve && Unit.Alive())
			{
				Unit.bReserve = false;
				Unit.NextAt = Now;
				AddLog(FString::Printf(TEXT("%s jumps in from the reserve!"), *Unit.DisplayName));
			}
		}
		return false;
	}
	if (!bActiveAlive)
	{
		Result = EBattleResult::Defeat;
		AddLog(TEXT("The party has fallen..."));
		return true;
	}
	return false;
}

// =============================================================================================
// Skills and hits
// =============================================================================================

FSkillDef FBattle::BasicAttack(int32 Actor) const
{
	FSkillDef Attack;
	Attack.Id = TEXT("attack");
	Attack.Name = TEXT("Attack");
	Attack.Kind = ESkillKind::Damage;
	Attack.Type = Units[Actor].Def->Weapon;
	Attack.Target = ETarget::Enemy;
	Attack.Power = 1.f;
	Attack.Desc = TEXT("Weapon hit, +1 Focus");
	return Attack;
}

EEdgeResult FBattle::ExecuteSkill(int32 Actor, const FSkillDef& Skill, int32 Target, bool bIsAttack)
{
	FCombatant& Unit = Units[Actor];
	LastActor = Actor;
	++LastAct.Count;
	LastAct.Id = Skill.Id;
	LastAct.Name = Skill.Name;
	const TGuardValue<FString> Showing(ShowSkill, Skill.Id);
	const int32 OldFx = Fx.Num();
	LastAct.Type = Skill.Type;
	LastAct.bWeapon = bIsAttack || (Skill.Kind == ESkillKind::Damage && (Skill.Type == EDmg::Slash || Skill.Type == EDmg::Pierce || Skill.Type == EDmg::Blunt || Skill.Type == EDmg::None));
	LastAct.bBig = Skill.bBurst || Skill.bTelegraph || Skill.Has(TEXT("once"));

	// Costs
	Unit.SP = FMath::Max(0, Unit.SP - SPCost(Actor, Skill));
	Unit.Focus = FMath::Max(0, Unit.Focus - Skill.FocusCost);
	if (Skill.Has(TEXT("once")))
	{
		++Unit.FinalUses.FindOrAdd(Skill.Id);
	}
	if (Skill.HPCostPct > 0.f)
	{
		const bool bFree = Unit.Def->HasMod(TEXT("p_freehp")) && !Unit.bFreeHPUsed;   // Free Offering
		Unit.bFreeHPUsed = true;
		Unit.HP = bFree ? Unit.HP : FMath::Max(1, Unit.HP - FMath::RoundToInt(Skill.HPCostPct * Unit.MaxHP));
	}
	if (Skill.Has(TEXT("hpall")))
	{
		Unit.HP = 1;   // Nothing Left
	}
	if (Skill.Has(TEXT("hpcurrent")))
	{
		Unit.HP = FMath::Max(1, Unit.HP - FMath::RoundToInt(Skill.Value(TEXT("hpcurrent")) * Unit.HP));
	}
	CheckGrimResolve(Actor);
	if (bIsAttack && !bFocusGained)
	{
		bFocusGained = true;
		Unit.Focus = FMath::Min(Db->Tuning.MaxFocus, Unit.Focus + 1);
	}

	// Who it hits. Single-target attacks on the party must go to a taunting unit.
	TArray<int32> Targets;
	switch (Skill.Target)
	{
	case ETarget::Self:
		Targets.Add(Actor);
		break;
	case ETarget::Enemy:
	case ETarget::Ally:
	case ETarget::FallenAlly:
	case ETarget::OtherAlly:
	{
		const TArray<int32> Options = TargetsFor(Actor, Skill.Target);
		if (Options.Contains(Target))
		{
			Targets.Add(Target);
		}
		else if (Options.Num() > 0)
		{
			Targets.Add(Options[0]);
		}
		if (Skill.Target == ETarget::Enemy)
		{
			for (int32 Index : Options)
			{
				if (Units[Index].Has(EStatus::Taunt) && !Unit.Has(EStatus::Confusion))
				{
					Targets = { Index };
					break;
				}
			}
		}
		break;
	}
	default:
		Targets = TargetsFor(Actor, Skill.Target);
		break;
	}

	AddLog(FString::Printf(TEXT("%s: %s%s"), *Unit.DisplayName, *Skill.Name,
		Targets.Num() == 1 && Targets[0] != Actor ? *FString::Printf(TEXT(" -> %s"), *Units[Targets[0]].DisplayName) : TEXT("")));

	EEdgeResult Outcome = EEdgeResult::Normal;
	switch (Skill.Kind)
	{
	case ESkillKind::Damage:
		Outcome = DoDamage(Actor, Skill, Targets);
		break;

	case ESkillKind::Heal:
		for (int32 Index : Targets)
		{
			Heal(Actor, Index, Skill);
		}
		break;

	case ESkillKind::Buff:
	case ESkillKind::Status:
		for (int32 Index : Targets)
		{
			if (Skill.Has(TEXT("cleanse")))
			{
				RemoveBadStatuses(Index);
			}
			if (Skill.Has(TEXT("cover")) && Index != Actor)
			{
				Units[Index].CoveredBy = Actor;
				AddPopup(Index, TEXT("COVERED"), ColInfo);
			}
			for (const FStatusApply& Apply : Skill.Statuses)
			{
				TryApplyStatus(Actor, Index, Apply);
			}
			AddFx(Index, Units[Index].bEnemy == Unit.bEnemy ? EFxKind::Buff : EFxKind::Debuff);
			if (Skill.Has(TEXT("actnext")))
			{
				Units[Index].NextAt = Now - 0.001;   // Borrowed Time: before anyone else, but the turn after comes later
				Units[Index].LateDelay += static_cast<int32>(Skill.Value(TEXT("actnext")));
				AddPopup(Index, TEXT("ACTS NEXT"), ColCrit);
			}
		}
		if (Skill.Has(TEXT("unbreakable")))
		{
			FStatusApply Apply;
			Apply.Status = EStatus::Unbreakable;
			TryApplyStatus(Actor, Actor, Apply);
		}
		break;

	case ESkillKind::Utility:
		if (Skill.Has(TEXT("summon")))
		{
			for (int32 i = 0; i < Units.Num(); ++i)
			{
				FCombatant& Helper = Units[i];
				if (Helper.bEnemy == Unit.bEnemy && Helper.Def->bBound && !Helper.Alive())
				{
					Helper.HP = Helper.MaxHP;
					Helper.Guard = Helper.MaxGuard;
					Helper.bBroken = false;
					Helper.NextAt = Now + EffectiveDelay(Helper, Db->Tuning.TurnDelay);
					AddPopup(i, TEXT("RETURNS"), ColSurge);
					AddFx(i, EFxKind::Buff);
				}
			}
		}
		for (int32 Index : Targets)
		{
			if (Skill.Has(TEXT("reveal")))
			{
				for (int32 Type = 0; Type < Combat::NumAffinityTypes; ++Type)
				{
					Units[Index].Known.Add(static_cast<EDmg>(Type));
				}
				AddLog(FString::Printf(TEXT("%s's weaknesses are revealed."), *Units[Index].DisplayName));
				AddPopup(Index, TEXT("ANALYZED"), ColInfo);
			}
			for (const FStatusApply& Apply : Skill.Statuses)
			{
				TryApplyStatus(Actor, Index, Apply);   // Unravel
			}
			if (Skill.Has(TEXT("steal")) && ItemCounts.Num() > 0)
			{
				if (Rng.FRand() < 0.4f + Unit.Def->LCK / 400.f)
				{
					const int32 Item = Rng.RandRange(0, ItemCounts.Num() - 1);
					++ItemCounts[Item];
					AddLog(FString::Printf(TEXT("Stole a %s!"), *Db->Items[Item].Name));
					AddPopup(Index, TEXT("STOLEN"), ColInfo);
				}
				else
				{
					AddPopup(Index, TEXT("NOTHING"), ColInfo);
				}
			}
		}
		break;
	}

	// Skills such as Analyze change nothing you can see, but they have a picture too.
	if (Skill.Kind != ESkillKind::Damage && Fx.Num() == OldFx)
	{
		for (int32 Index : Targets) { AddFx(Index, Units[Index].bEnemy == Unit.bEnemy ? EFxKind::Buff : EFxKind::Debuff); }
	}
	if (Skill.Has(TEXT("stealfocus")))
	{
		for (int32 Index : Targets)
		{
			const int32 Taken = FMath::Min(Units[Index].Focus, static_cast<int32>(Skill.Value(TEXT("stealfocus"), 1.f)));
			Units[Index].Focus -= Taken;
			if (Taken > 0) { AddPopup(Index, FString::Printf(TEXT("-%d FOCUS"), Taken), ColBad); }
		}
	}
	// Timeline push (Pin, Hamstring, Time Thief)
	if (Skill.Has(TEXT("push")))
	{
		for (int32 Index : Targets)
		{
			const FCombatant& Pushed = Units[Index];
			if (Pushed.Active() && Pushed.bEnemy != Unit.bEnemy)
			{
				PushBack(Index, Skill.Value(TEXT("push")));
			}
		}
	}
	if (Skill.Has(TEXT("focusall")))
	{
		for (FCombatant& Ally : Units)
		{
			if (Ally.bEnemy == Unit.bEnemy && Ally.Active())
			{
				Ally.Focus = FMath::Min(Db->Tuning.MaxFocus, Ally.Focus + static_cast<int32>(Skill.Value(TEXT("focusall"))));
			}
		}
	}
	if (Skill.Has(TEXT("regenlowest")) && Outcome <= EEdgeResult::Bonus)
	{
		int32 Lowest = Actor;   // Chime
		for (int32 Index : TargetsFor(Actor, ETarget::Ally))
		{
			Lowest = Units[Index].HP * Units[Lowest].MaxHP < Units[Lowest].HP * Units[Index].MaxHP ? Index : Lowest;
		}
		FStatusApply Regen;
		Regen.Status = EStatus::Regen;
		TryApplyStatus(Actor, Lowest, Regen);
	}
	if (Skill.Has(TEXT("nextedge")))
	{
		Unit.NextEdge += static_cast<int32>(Skill.Value(TEXT("nextedge"), 1.f));   // Blood Price
	}
	if (Skill.Has(TEXT("flickerall")))
	{
		for (int32 Index : TargetsFor(Actor, ETarget::AllAllies))   // Rally
		{
			const int32 Count = FMath::Max(1, static_cast<int32>(Skill.Value(TEXT("flickerall"), 1.f)));
			if (Index != Actor && Units[Index].NextFlicker < Count)
			{
				Units[Index].NextFlicker = Count;
				AddPopup(Index, FString::Printf(TEXT("+%d FLICKERING"), Count), ColCrit);
			}
		}
	}
	if (Skill.Has(TEXT("giveflicker")) && CanPass(Actor))
	{
		const int32 Ally = NextAlly(Actor);
		Units[Ally].bPassed = true;
		AddPopup(Ally, TEXT("+1 FLICKERING"), ColCrit);
	}
	return Outcome;
}

/** Power with everything the user has built up: Kindle charges, blocked attacks, low HP. */
float FBattle::PowerOf(int32 Actor, const FSkillDef& Skill) const
{
	const FCombatant& Unit = Units[Actor];
	float Power = Skill.Power + (Skill.Value(TEXT("kindle")) + Skill.Value(TEXT("kindlekeep"))) * Unit.Kindle;
	Power += Unit.HP < 0.25f * Unit.MaxHP ? Skill.Value(TEXT("lowhp")) : 0.f;
	if (Unit.Def->Mechanic == TEXT("twinblood") && ((Skill.Type == EDmg::Light && Unit.LastBlood == EDmg::Dark) || (Skill.Type == EDmg::Dark && Unit.LastBlood == EDmg::Light)))
	{
		Power *= 1.f + Db->Tuning.TwinBlood;
	}
	return Power + FMath::Min(Skill.Value(TEXT("blocksmax")), Skill.Value(TEXT("blocks")) * Unit.Blocks);
}

/** Ash: +1% damage per 2% missing HP, up to +40%. With Deep Pact 0.8% per 1%, up to +80%. */
float FBattle::PactBonus(const FCombatant& Unit, int32 HP) const
{
	if (Unit.Def->Mechanic != TEXT("pact")) { return 0.f; }
	const float Missing = 1.f - static_cast<float>(HP) / Unit.MaxHP;
	const float Deep = Unit.Def->Mod(TEXT("p_pact"));
	return Deep > 0.f ? Deep * Missing : FMath::Min(0.4f, Missing * 0.5f);
}

/** Hits that are always added: Fracture on multi-hit spells, Overcharge on any spell. */
int32 FBattle::ExtraHits(int32 Actor, const FSkillDef& Skill) const
{
	const FCombatant& Unit = Units[Actor];
	if (Skill.Kind != ESkillKind::Damage || Combat::IsPhysical(Skill.Type)) { return 0; }
	int32 Extra = Skill.Hits + Skill.BonusHits > 1 ? static_cast<int32>(Unit.Def->Mod(TEXT("p_multihit"))) : 0;
	if (const FStatusState* Charge = Unit.Statuses.Find(EStatus::Overcharge))
	{
		Extra += Charge->Value > 0.f ? FMath::RoundToInt(Charge->Value) : 2;
	}
	return Extra;
}

EEdgeResult FBattle::DoDamage(int32 Actor, const FSkillDef& Skill, const TArray<int32>& Targets)
{
	FCombatant& Unit = Units[Actor];
	const float Power = PowerOf(Actor, Skill);
	Unit.Kindle = Skill.Has(TEXT("kindle")) ? 0 : Unit.Kindle;
	bOathHit = false;

	// Hits: base, plus bonus hits rolled with Agility, plus Overcharge on spells.
	int32 HitCount = Skill.Hits;
	const float BonusChance = Unit.Def->AGI / (Unit.Def->AGI + 200.f);
	for (int32 Bonus = 0; Bonus < Skill.BonusHits; ++Bonus)
	{
		HitCount += Rng.FRand() < BonusChance ? 1 : 0;
	}
	HitCount += ExtraHits(Actor, Skill);
	if (!Combat::IsPhysical(Skill.Type)) { Unit.Statuses.Remove(EStatus::Overcharge); }

	const bool bPoise = Unit.Has(EStatus::Poise);
	bool bLanded = false, bBonus = false, bWeak = false, bBlock = false, bDrain = false, bRepel = false, bTried = false;
	int32 TotalDamage = 0;
	TArray<int32> Advanced;
	TArray<int32> Hit;

	auto OneHit = [&](int32 Target)
	{
		if (!Units[Target].Alive() || !Unit.Alive())
		{
			return;
		}
		const FHitOutcome Outcome = ResolveHit(Actor, Target, Skill, Power, bPoise);
		bTried = true;
		if (Outcome.bLanded)
		{
			bLanded = true;
			Hit.AddUnique(Outcome.Target);
			TotalDamage += Outcome.Damage;
		}
		bBonus |= Outcome.bBonus;
		bWeak |= Outcome.bWeak;
		bBlock |= Outcome.bBlock;
		bDrain |= Outcome.bDrain;
		bRepel |= Outcome.bRepel;
		if ((Outcome.bBlock || Outcome.bDrain || Outcome.bRepel) && !Advanced.Contains(Outcome.Target))
		{
			Advanced.Add(Outcome.Target);
			Units[Outcome.Target].Blocks += Outcome.bBlock ? 1 : 0;
			AdvanceUnit(Outcome.Target);
			if (Units[Outcome.Target].Def->HasPassive(TEXT("riposte")))
			{
				Units[Outcome.Target].NextEdge = FMath::Max(1, Units[Outcome.Target].NextEdge);
			}
		}
	};

	if (Skill.Target == ETarget::RandomEnemies)
	{
		for (int32 Count = 0; Count < HitCount; ++Count)
		{
			TArray<int32> Alive;
			for (int32 Index : Targets)
			{
				if (Units[Index].Alive())
				{
					Alive.Add(Index);
				}
			}
			if (Alive.Num() == 0)
			{
				break;
			}
			OneHit(Alive[Rng.RandRange(0, Alive.Num() - 1)]);
		}
	}
	else
	{
		for (int32 Target : Targets)
		{
			for (int32 Count = 0; Count < HitCount; ++Count)
			{
				OneHit(Target);
			}
		}
	}

	if (Skill.Has(TEXT("guardall")))
	{
		for (int32 Target : Targets)
		{
			if (Units[Target].Alive())
			{
				RemoveGuard(Target, static_cast<int32>(Skill.Value(TEXT("guardall"), 1.f)));
			}
		}
	}
	for (int32 Target : Hit)
	{
		if (Skill.Has(TEXT("dispel")))
		{
			for (EStatus Good : { EStatus::Bravery, EStatus::Protect, EStatus::Shell }) { Units[Target].Statuses.Remove(Good); }
		}
		for (const FStatusApply& Apply : Skill.Statuses)
		{
			TryApplyStatus(Actor, Target, Apply);
		}
	}
	if (Skill.Has(TEXT("lifesteal")) && TotalDamage > 0 && Unit.Alive())
	{
		const int32 Amount = FMath::RoundToInt(TotalDamage * Skill.Value(TEXT("lifesteal")));
		Unit.HP = FMath::Min(Unit.MaxHP, Unit.HP + Amount);
		AddPopup(Actor, FString::Printf(TEXT("+%d"), Amount), ColHeal);
	}

	if (bOathHit)
	{
		// Oath of Stone covers whole attacks, however many hits they have.
		bOathHit = false;
		for (FCombatant& Ally : Units)
		{
			FStatusState* Oath = Ally.bEnemy != Unit.bEnemy ? Ally.Statuses.Find(EStatus::Oath) : nullptr;
			if (Oath && --Oath->Stacks <= 0) { Ally.Statuses.Remove(EStatus::Oath); }
		}
	}

	if (Skill.Type == EDmg::Light || Skill.Type == EDmg::Dark) { Unit.LastBlood = Skill.Type; }
	for (int32 Target : Targets)
	{
		FCombatant& Reader = Units[Target];
		if (bTried && Reader.Alive() && Reader.ReadMoves() > 0 && !Skill.bBurst && Skill.Type != EDmg::Primordial && !Reader.Read.Contains(MoveKey(Actor, Skill)))
		{
			Reader.Read.Add(MoveKey(Actor, Skill));
			while (Reader.Read.Num() > Reader.ReadMoves()) { Reader.Read.RemoveAt(0); }
		}
	}

	// Poise is spent once the attack lands. An action that spends Poise can't grant a new one.
	Unit.bAttacked = true;
	Unit.bGrudge = false;
	Unit.Statuses.Remove(EStatus::Empower);   // spent by any attack, hit or not
	const bool bSpentPoise = bPoise && (bLanded || bBlock || bDrain || bRepel) && Skill.Type != EDmg::Primordial;
	if (bSpentPoise)
	{
		Unit.Statuses.Remove(EStatus::Poise);
		if (!Unit.bEnemy)
		{
			++Stats.PoiseCrits;   // counted once per attack, not per hit
		}
	}
	else if (bWeak)
	{
		TryPoise(Actor);
	}
	if (Skill.Has(TEXT("killpoise")) && Hit.ContainsByPredicate([this](int32 Index) { return !Units[Index].Alive(); }))
	{
		FStatusApply Poise;   // Soul Reap
		Poise.Status = EStatus::Poise;
		TryApplyStatus(Actor, Actor, Poise);
	}

	// One result per action: the worst one counts. A dodge only counts if nobody was hit.
	if (bRepel)              { return EEdgeResult::Repel; }
	if (bDrain)              { return EEdgeResult::Drain; }
	if (bBlock)              { return EEdgeResult::Block; }
	if (bTried && !bLanded)  { return EEdgeResult::Miss; }
	return bBonus ? EEdgeResult::Bonus : EEdgeResult::Normal;
}

EDmg FBattle::TypeOf(int32 Actor, int32 Target, const FSkillDef& Skill) const
{
	EDmg Type = Skill.Type == EDmg::None ? Units[Actor].Def->Weapon : Skill.Type;
	if (Skill.Has(TEXT("bestof")))
	{
		TArray<FString> Choices;
		Skill.Text(TEXT("bestof")).ParseIntoArray(Choices, TEXT(","));
		float Best = -10.f;
		for (const FString& Choice : Choices)
		{
			const EDmg Option = Combat::ParseDmg(Choice);
			if (Option != EDmg::None && Units[Target].AffinityOf(Option) > Best)
			{
				Best = Units[Target].AffinityOf(Option);
				Type = Option;
			}
		}
	}
	return Type;
}

float FBattle::HitChance(int32 Actor, int32 Target, EDmg Type) const
{
	const FCombatant& Victim = Units[Target];
	if (Type == EDmg::Primordial)                                        { return 1.f; }
	if (Victim.Has(EStatus::SureDodge))                                { return 0.f; }
	if (!Combat::IsPhysical(Type) || Victim.Has(EStatus::Sleep))       { return 1.f; }
	return FMath::Clamp(Db->Tuning.BaseHit - EvadeOf(Victim) - (Units[Actor].Has(EStatus::Blind) ? 0.5f : 0.f) + Units[Actor].Def->Mod(TEXT("p_hit")), 0.05f, 1.f);
}

/** Physical attacks can crit; spells only with Poise; Primordial never. */
float FBattle::CritChance(int32 Actor, EDmg Type, const FSkillDef* Skill) const
{
	if (Type == EDmg::Primordial)                 { return 0.f; }
	if (Units[Actor].Has(EStatus::Poise))       { return 1.f; }
	return Combat::IsPhysical(Type) ? FMath::Min(1.f, CritOf(Units[Actor]) + (Skill ? Skill->Value(TEXT("critup")) : 0.f)) : 0.f;   // a skill's own crit bonus goes past the cap
}

/** The lower-level side takes more damage. The other way round nothing changes: nobody deals less for being low. Being above an elite or boss only counts for 10 levels. */
float FBattle::LevelFactor(const FCombatant& Attacker, const FCombatant& Victim) const
{
	const FTuning& T = Db->Tuning;
	int32 Diff = Attacker.Level - Victim.Level;
	if (!Attacker.bEnemy && Victim.bEnemy && (Victim.Def->bBoss || Victim.Def->bElite))
	{
		Diff = FMath::Min(Diff, T.LevelCapBoss);
	}
	return FMath::Clamp(1.f + T.LevelStep * Diff, 1.f, T.LevelMax);
}

/** Extra damage from the attacker's passive skills, capped so they cannot be stacked into one-shots. */
float FBattle::PassiveDamage(const FCombatant& Attacker, const FCombatant& Victim, EDmg Type) const
{
	const FUnitDef& Def = *Attacker.Def;
	if (Def.Mods.Num() == 0)
	{
		return 0.f;
	}
	float Bonus = Def.HasMod(FString::Printf(TEXT("p_type:%s"), Combat::DmgName(Type))) ? 0.15f : 0.f;
	Bonus += Def.HasMod(TEXT("p_vs:Chill")) && Victim.Has(EStatus::Chill) ? 0.15f : 0.f;
	Bonus += Def.HasMod(TEXT("p_vs:Bleed")) && Victim.Has(EStatus::Bleed) ? 0.15f : 0.f;
	Bonus += Attacker.HP * 2 < Attacker.MaxHP ? Def.Mod(TEXT("p_low")) : 0.f;
	Bonus += Victim.HP < 0.3f * Victim.MaxHP ? Def.Mod(TEXT("p_execute")) : 0.f;
	Bonus += !Attacker.bAttacked ? Def.Mod(TEXT("p_first")) : 0.f;
	Bonus += Attacker.bGrudge ? Def.Mod(TEXT("p_grudge")) : 0.f;
	return FMath::Min(Bonus, Db->Tuning.PassiveCap);
}

int32 FBattle::SPCost(int32 Actor, const FSkillDef& Skill) const
{
	return FMath::RoundToInt(Skill.SPCost * (1.f - Units[Actor].Def->Mod(TEXT("p_spcost"))));
}

float FBattle::StatusResistOf(const FCombatant& Unit) const
{
	return 0.25f * Unit.Def->END + 0.15f * Unit.Def->LCK + Unit.Def->Mod(TEXT("p_resist")) - (Unit.Has(EStatus::Chill) ? 20.f : 0.f);
}

void FBattle::CheckGrimResolve(int32 Index)
{
	FCombatant& Unit = Units[Index];
	if (Unit.Alive() && !Unit.bGrimUsed && Unit.HP < 0.25f * Unit.MaxHP && Unit.Def->HasMod(TEXT("p_grim")))
	{
		Unit.bGrimUsed = true;
		FStatusApply Bravery;
		Bravery.Status = EStatus::Bravery;
		TryApplyStatus(Index, Index, Bravery);
		FStatusApply Poise;
		Poise.Status = EStatus::Poise;
		TryApplyStatus(Index, Index, Poise);
	}
}

/** Damage before affinity, crit and the random +-5%: Power x Scale x Atk^2 / (Atk + Def) x modifiers. */
float FBattle::RawDamage(int32 Actor, int32 Target, const FSkillDef& Skill, EDmg Type, float Power, bool bIgnoreDefense) const
{
	const FTuning& T = Db->Tuning;
	const FCombatant& Attacker = Units[Actor];
	const FCombatant& Victim = Units[Target];
	const bool bPhysical = Combat::IsPhysical(Type);

	float Atk = Skill.Has(TEXT("usedex")) ? static_cast<float>(Attacker.Def->DEX) : AttackStat(*Attacker.Def, Type);
	if (Attacker.Has(EStatus::Bravery)) { Atk *= 1.25f; }
	if (Attacker.Has(EStatus::Weaken))  { Atk *= 0.75f; }
	float Def = 0.7f * Victim.Def->END + 0.3f * (bPhysical ? Victim.Def->DEX : Victim.Def->MAG);
	if (Type == EDmg::Pierce)          { Def *= 0.8f; }
	if (Victim.Has(EStatus::Brittle))  { Def *= 0.75f; }
	if (Victim.Has(EStatus::Poison))   { Def *= 1.f - 0.01f * Victim.StacksOf(EStatus::Poison); }
	Def = bIgnoreDefense ? 0.f : FMath::Max(1.f, Def);

	if (Victim.Has(EStatus::Burn)) { Power += Skill.Value(TEXT("vsburn")); }
	float Amount = Power * T.DamageScale * Atk * Atk / (Atk + Def) * LevelFactor(Attacker, Victim) * (1.f + PassiveDamage(Attacker, Victim, Type));
	if (Attacker.bEnemy)
	{
		// More Edge = softer hits. EnemyDamageMult is the one knob for overall difficulty.
		const int32 Slot = FMath::Clamp(Attacker.Def->Edge - 1, 0, T.EdgeDamage.Num() - 1);
		Amount *= T.EnemyDamageMult * T.EdgeDamage[Slot];
		if ((Attacker.Def->bBoss || Attacker.Def->bElite) && Attacker.Def->Level >= T.LateLevel) { Amount *= T.LateDamage + T.LateDamagePerLevel * (Attacker.Def->Level - T.LateLevel); }
	}
	if (Attacker.Has(EStatus::Empower))
	{
		Amount = Amount * T.EmpowerMult + (Victim.bEnemy ? 0.f : T.EmpowerMaxHP * FMath::Min(1.f, Power) * Victim.MaxHP);
	}
	if (Victim.bBroken) { Amount *= T.BreakMult; }
	if (Victim.Def->AllyShield > 0.f) { Amount *= FMath::Max(0.1f, 1.f - Victim.Def->AllyShield * Helpers(Target)); }
	Amount *= 1.f + PactBonus(Attacker, Attacker.HP);
	if (Skill.Has(TEXT("cheapshot")) && (Victim.Has(EStatus::Sleep) || Victim.Has(EStatus::Confusion) || Victim.Has(EStatus::Charm)))
	{
		Amount *= Skill.Value(TEXT("cheapshot"), 2.f);
	}
	if (bPhysical) { Amount *= 1.f - Victim.Def->Mod(TEXT("p_physdef")); }
	if (bPhysical && Victim.Has(EStatus::Protect)) { Amount *= 0.7f; }
	if (!bPhysical && Victim.Has(EStatus::Shell))  { Amount *= 0.7f; }
	if (Victim.Has(EStatus::Defending))            { Amount *= T.DefendDamage; }
	return Amount * (1.f + 0.02f * Victim.StacksOf(EStatus::Burn));
}

FBattle::FHitOutcome FBattle::ResolveHit(int32 Actor, int32 Target, const FSkillDef& Skill, float Power, bool bPoiseCrit)
{
	FHitOutcome Outcome;
	const FTuning& T = Db->Tuning;

	// Cover: an ally takes hits aimed at this unit.
	const int32 Coverer = Units[Target].CoveredBy;
	if (Units.IsValidIndex(Coverer) && Units[Coverer].Active() && Units[Target].bEnemy != Units[Actor].bEnemy)
	{
		Target = Coverer;
	}
	Outcome.Target = Target;
	FCombatant& Attacker = Units[Actor];
	FCombatant& Victim = Units[Target];
	const EDmg Type = TypeOf(Actor, Target, Skill);
	const bool bPhysical = Combat::IsPhysical(Type);
	const bool bPrimordial = Type == EDmg::Primordial;

	// Attacked while defending: +1 flickering Edge next turn. Once per Defend.
	if (Victim.Has(EStatus::Defending) && Victim.bEnemy != Attacker.bEnemy && Victim.NextFlicker < T.DefendEdge)
	{
		Victim.NextFlicker = T.DefendEdge;
		AddPopup(Target, TEXT("FLICKER NEXT TURN"), ColInfo);
	}

	// Dodge
	if (Rng.FRand() >= HitChance(Actor, Target, Type))
	{
		Victim.Statuses.Remove(EStatus::SureDodge);
		AddPopup(Target, TEXT("MISS"), ColInfo);
		if (!Victim.bEnemy)
		{
			++Stats.Dodges;
		}
		TryPoise(Target);
		return Outcome;
	}

	// Affinity: weak, resist, block, drain. Being hit once reveals it.
	if (IsRead(Actor, Target, Skill, Type))
	{
		AddLog(FString::Printf(TEXT("%s has seen %s before."), *Victim.DisplayName, *MoveKey(Actor, Skill)));
		AddPopup(Target, TEXT("READ"), ColSurge, 0.2f);
		AddFx(Target, EFxKind::Guard);
		Outcome.bBlock = true;
		TryPoise(Target);
		return Outcome;
	}
	const float Affinity = bPrimordial ? 1.f : Victim.AffinityOf(Type);
	Victim.Known.Add(Type);
	AddFx(Target, Affinity < 0.01f ? EFxKind::Guard : EFxKind::Hit, Type, Skill.Tier());
	if (FMath::IsNearlyZero(Affinity))
	{
		AddPopup(Target, TEXT("BLOCK"), ColInfo, 0.2f);
		Outcome.bBlock = true;
		TryPoise(Target);
		return Outcome;
	}
	float Amount = RawDamage(Actor, Target, Skill, Type, Power) * Rng.FRandRange(0.95f, 1.05f);
	if (Affinity < -1.5f)
	{
		// Repel: the attack hits its own user, at full force (Defense ignored). Only the user's own affinity helps.
		const float Own = Attacker.AffinityOf(Type);
		const float Share = Attacker.bEnemy ? 0.f : T.RepelMaxHP * FMath::Min(1.f, Power) * Attacker.MaxHP;
		const float Bounce = (RawDamage(Actor, Actor, Skill, Type, Power, true) + Share) * FMath::Max(0.f, Own > 1.01f ? T.WeakMult : Own) * (bPoiseCrit ? T.CritMult : 1.f);
		AddPopup(Target, TEXT("REPEL"), ColSurge);
		AddFx(Actor, EFxKind::Hit, Type, Skill.Tier());
		if (Bounce >= 1.f || Skill.Has(TEXT("hpall")))   // Nothing Left: its user always falls
		{
			Damage(Actor, FMath::Max(1, FMath::RoundToInt(Bounce)), ColSurge, TEXT("REPEL "));
		}
		++Stats.Repels;
		Outcome.bRepel = true;
		TryPoise(Target);
		return Outcome;
	}
	if (Affinity < 0.f)
	{
		const int32 Healed = FMath::RoundToInt(Amount * T.DrainHeal);
		Victim.HP = FMath::Min(Victim.MaxHP, Victim.HP + Healed);
		AddPopup(Target, FString::Printf(TEXT("DRAIN +%d"), Healed), ColHeal);
		Outcome.bDrain = true;
		TryPoise(Target);
		return Outcome;
	}

	const bool bWeakHit = Affinity > 1.01f;
	Amount *= bWeakHit ? T.WeakMult : Affinity;
	const bool bCrit = !bPrimordial && (bPoiseCrit || (Skill.Has(TEXT("brittlecrit")) && Victim.Has(EStatus::Brittle)) || Rng.FRand() < (bPhysical ? CritChance(Actor, Type, &Skill) : 0.f));
	if (bCrit)
	{
		Amount *= T.CritMult;
	}

	// Shield block (Brannoc's passive, or Counter Stance): half damage, and the attacker pays for it.
	const float OwnBlock = Victim.Def->BlockChance + Victim.Def->Mod(TEXT("p_block"));
	const float BlockChance = Victim.Has(EStatus::Counter) ? FMath::Max(0.75f, OwnBlock) : OwnBlock;
	const bool bOath = !bPrimordial && Victim.Has(EStatus::Oath) && Attacker.bEnemy != Victim.bEnemy;   // Oath of Stone: spells too
	bOathHit |= bOath;
	const bool bShieldBlock = bOath || bPhysical && BlockChance > 0.f && !Victim.Has(EStatus::Sleep) && Rng.FRand() < BlockChance;
	if (bShieldBlock)
	{
		Amount *= 0.5f;
		AddPopup(Target, TEXT("BLOCK"), ColInfo, 0.2f);
	}

	const bool bDefending = Victim.Has(EStatus::Defending);
	int32 Final = FMath::Max(1, FMath::RoundToInt(Amount));
	if (FStatusState* Ward = Victim.Statuses.Find(EStatus::Ward))
	{
		const int32 Absorbed = FMath::Min(Final, FMath::RoundToInt(Ward->Value));
		Final -= Absorbed;
		Victim.Statuses.Remove(EStatus::Ward);
		AddPopup(Target, FString::Printf(TEXT("WARD -%d"), Absorbed), ColInfo);
	}
	const FString Prefix = bCrit && bWeakHit ? TEXT("WEAK CRIT ") : bCrit ? TEXT("CRIT ") : bWeakHit ? TEXT("WEAK ") : TEXT("");
	Damage(Target, Final, bWeakHit ? ColWeak : bCrit ? ColCrit : ColDamage, Prefix);
	Outcome.bLanded = true;
	Victim.bGrudge |= Final >= 0.25f * Victim.MaxHP && Victim.Def->Mod(TEXT("p_grudge")) > 0.f;
	Outcome.Damage = Final;
	Outcome.bWeak = bWeakHit;
	Outcome.bBlock = bShieldBlock;
	Outcome.bBonus = (bWeakHit || bCrit) && !bDefending;   // Defend denies the bonus

	if (Final > 0 && Victim.Has(EStatus::Sleep))
	{
		Victim.Statuses.Remove(EStatus::Sleep);
		Victim.ControlImmune.Add(EStatus::Sleep, 2);
		AddPopup(Target, TEXT("WAKES"), ColInfo);
	}
	if (Victim.Has(EStatus::Confusion) && Rng.FRand() < 0.5f)
	{
		Victim.Statuses.Remove(EStatus::Confusion);
		Victim.ControlImmune.Add(EStatus::Confusion, 2);
	}
	if (bCrit && Type == EDmg::Slash)
	{
		FStatusApply Bleeding;
		Bleeding.Status = EStatus::Bleed;
		TryApplyStatus(Actor, Target, Bleeding);
	}

	if (bWeakHit && Victim.Alive())
	{
		if (!Attacker.bEnemy)
		{
			++Stats.WeaknessHits;
		}
		int32 Shields = Type == EDmg::Blunt ? 2 : 1;
		if (Skill.Has(TEXT("brittleguard")) && Victim.Has(EStatus::Brittle))
		{
			Shields += static_cast<int32>(Skill.Value(TEXT("brittleguard"), 1.f));
		}
		RemoveGuard(Target, Shields);
	}

	if (bShieldBlock && Victim.Alive())
	{
		TryPoise(Target);
		if (Victim.Has(EStatus::Counter) && Attacker.Alive() && !bInCounter)
		{
			bInCounter = true;
			FSkillDef Counter = BasicAttack(Target);
			Counter.Name = TEXT("Counter");
			AddLog(FString::Printf(TEXT("%s counters!"), *Victim.DisplayName));
			ResolveHit(Target, Actor, Counter, 1.5f, false);
			bInCounter = false;
		}
	}
	return Outcome;
}

FString FBattle::DescribeAttack(int32 Actor, const FSkillDef& Skill, int32 Target) const
{
	const EDmg Type = TypeOf(Actor, Target, Skill);
	const FCombatant& Victim = Units[Target];
	if (IsRead(Actor, Target, Skill, Type)) { return TEXT("He has READ this move: blocked, lose 2 more"); }
	const bool bKnown = Type == EDmg::Primordial || Victim.Known.Contains(Type);
	const float Affinity = Type == EDmg::Primordial || !bKnown ? 1.f : Victim.AffinityOf(Type);
	if (bKnown && FMath::IsNearlyZero(Affinity)) { return TEXT("BLOCKS it: lose 2 more, it advances"); }
	if (bKnown && Affinity < -1.5f)              { return TEXT("REPELS it: lose ALL and take the hit yourself"); }
	if (bKnown && Affinity < 0.f)                { return TEXT("DRAINS it: lose ALL, it advances"); }

	FString Line = !bKnown ? FString::Printf(TEXT("%s: untested ?"), Combat::DmgName(Type))
		: Affinity > 1.01f ? (Skill.bBurst || Solid == 0 ? FString(TEXT("WEAK")) : FString(TEXT("WEAK: +1 flickering")))
		: Affinity < 0.99f ? FString(TEXT("Resists")) : FString(TEXT("Normal"));
	const float Pact = Skill.Has(TEXT("hpall")) ? (1.f + PactBonus(Units[Actor], 1)) / (1.f + PactBonus(Units[Actor], Units[Actor].HP)) : 1.f;
	const float Raw = Pact * RawDamage(Actor, Target, Skill, Type, PowerOf(Actor, Skill)) * Skill.Hits * (Affinity > 1.01f ? Db->Tuning.WeakMult : Affinity);
	Line += FString::Printf(TEXT("  Hit %d%%  ~%d"), FMath::RoundToInt(100.f * HitChance(Actor, Target, Type)), FMath::RoundToInt(Raw));
	const float Crit = CritChance(Actor, Type, &Skill);
	return Crit > 0.f ? Line + FString::Printf(TEXT("  Crit %d%%"), FMath::RoundToInt(100.f * Crit)) : Line;
}

// ---------------------------------------------------------------------------------------------
// Skill cards. Written from the data the rules use, so the text always matches what happens.
// ---------------------------------------------------------------------------------------------

namespace
{
	/** 1.0, 0.45 */
	FString Short(float Value) { return FString::SanitizeFloat(FMath::RoundToDouble(Value * 100.0) / 100.0); }
	int32 Percent(float Value) { return FMath::RoundToInt(100.f * Value); }

	const TCHAR* ReachName(const FSkillDef& Skill)
	{
		switch (Skill.Target)
		{
		case ETarget::Enemy:         return TEXT("One enemy");
		case ETarget::AllEnemies:    return TEXT("ALL enemies");
		case ETarget::RandomEnemies: return TEXT("Random enemies");
		case ETarget::Ally:          return Skill.Has(TEXT("cover")) ? TEXT("One other ally") : TEXT("One ally, or self");
		case ETarget::OtherAlly:     return TEXT("One other ally");
		case ETarget::AllAllies:     return TEXT("WHOLE party");
		case ETarget::FallenAlly:    return TEXT("One fallen ally");
		default:                     return TEXT("Self only");
		}
	}
}

FString FBattle::SkillKind(const FSkillDef& Skill)
{
	switch (Skill.Kind)
	{
	case ESkillKind::Damage:
	{
		const FString Tier = Skill.Tier() == ETier::Burst ? FString() : FString(Combat::TierName(Skill.Tier())) + TEXT(" ");
		return (Skill.Has(TEXT("bestof")) ? Skill.Text(TEXT("bestof")).Replace(TEXT(","), TEXT(" or ")) : Tier + Combat::DmgName(Skill.Type)) + TEXT(" damage");
	}
	case ESkillKind::Heal:    return Skill.Has(TEXT("revive")) ? TEXT("Revival") : TEXT("Healing");
	case ESkillKind::Buff:    return TEXT("Buff, no damage");
	case ESkillKind::Status:  return TEXT("Weakens, no damage");
	case ESkillKind::Passive: return TEXT("Passive");
	default:                  return TEXT("Special, no damage");
	}
}

FString FBattle::SkillReach(const FSkillDef& Skill)
{
	if (Skill.Kind == ESkillKind::Passive) { return TEXT("Always on"); }
	FString Out = ReachName(Skill);
	if (Skill.Hits + Skill.BonusHits > 1)
	{
		Out += Skill.BonusHits > 0 ? FString::Printf(TEXT(", %d to %d hits"), Skill.Hits, Skill.Hits + Skill.BonusHits) : FString::Printf(TEXT(", %d hits"), Skill.Hits);
	}
	return Out;
}

/** What a status does, with this caster's numbers. */
FString FBattle::StatusText(int32 Caster, const FStatusApply& Apply) const
{
	const FUnitDef& Def = *Units[Caster].Def;
	switch (Apply.Status)
	{
	case EStatus::Burn:        return TEXT("loses HP each turn and takes +2% damage. Stacks to 5");
	case EStatus::Chill:       return TEXT("Speed -30%, status resist -20");
	case EStatus::Unsteady:    return TEXT("Evade -20%");
	case EStatus::Shock:       return TEXT("waits 50% longer for its next turn");
	case EStatus::Poison:      return TEXT("loses HP each turn, Defense -1% per stack (up to 10)");
	case EStatus::Bleed:       return TEXT("loses HP each time it acts");
	case EStatus::Blind:       return TEXT("physical attacks hit 50% less often");
	case EStatus::Silence:     return TEXT("can't use skills");
	case EStatus::Sleep:       return TEXT("loses its turns until it is hit");
	case EStatus::Confusion:   return TEXT("may do nothing or attack anyone");
	case EStatus::Charm:       return TEXT("may do nothing or attack its own side");
	case EStatus::Fear:        return TEXT("25% to lose a turn, no Bursts");
	case EStatus::Weaken:      return TEXT("attack stats -25%");
	case EStatus::Brittle:     return TEXT("Defense -25%, ends Protect and Shell");
	case EStatus::Curse:       return TEXT("healing halved, can't earn Poise");
	case EStatus::Regen:       return FString::Printf(TEXT("heals %d%% of max HP each turn"), Percent(FMath::Max(0.05f, Def.Mod(TEXT("p_regen")))));
	case EStatus::Haste:       return TEXT("Speed +30%");
	case EStatus::Ward:        return FString::Printf(TEXT("the next hit does %d less damage"), FMath::RoundToInt(0.2f * Units[Caster].MaxHP));
	case EStatus::Bravery:     return TEXT("attack stats +25%");
	case EStatus::Protect:     return TEXT("physical damage taken -30%");
	case EStatus::Shell:       return TEXT("spell damage taken -30%");
	case EStatus::Keen:        return TEXT("crit chance +20%");
	case EStatus::Veil:        return TEXT("stops the next bad status");
	case EStatus::Poise:       return FString::Printf(TEXT("Evade +%d%%, the next attack crits"), Percent(Db->Tuning.PoiseEvade));
	case EStatus::Taunt:       return TEXT("single-target attacks must hit the user");
	case EStatus::EvadeUp:     return FString::Printf(TEXT("Evade +%d%%"), Percent(Apply.Value));
	case EStatus::Counter:     return TEXT("75% to block physical hits. Each block strikes back with 1.5 Power");
	case EStatus::Unbreakable: return TEXT("can't drop below 1 HP");
	case EStatus::SureDodge:   return TEXT("dodges the next attack, even a spell (not Primordial)");
	case EStatus::Overcharge:  return FString::Printf(TEXT("the next damage spell hits %d more times"), FMath::RoundToInt(Apply.Value > 0.f ? Apply.Value : 2.f));
	case EStatus::Empower:     return TEXT("the next attack does far more damage");
	case EStatus::Unraveled:   return TEXT("can't block, drain or repel by type");
	case EStatus::Vigil:       return TEXT("the first to fall gets up at once with 40% HP");
	case EStatus::Oath:        return FString::Printf(TEXT("blocks the next %d attacks on the party (half damage, not Primordial)"), Apply.Stacks);
	default:                   return FString();
	}
}

TArray<FSkillLine> FBattle::SkillLines(int32 Actor, const FSkillDef& Skill, int32 Target) const
{
	using EMood = FSkillLine::EMood;
	TArray<FSkillLine> Out;
	auto Add = [&Out](const TCHAR* Label, const FString& Text, EMood Mood = EMood::Plain) { Out.Add({ Label, Text, Mood }); };
	const FCombatant& Unit = Units[Actor];
	auto Has = [&Skill](const TCHAR* Key) { return Skill.Has(Key); };
	auto Value = [&Skill](const TCHAR* Key, float Default = 1.f) { return Skill.Value(Key, Default); };
	auto Whole = [&Skill](const TCHAR* Key) { return FMath::RoundToInt(Skill.Value(Key, 1.f)); };

	if (Skill.Kind == ESkillKind::Passive)
	{
		Add(TEXT("Effect"), Skill.Desc, EMood::Good);
		Add(TEXT("Use"), TEXT("Always on. It takes a skill slot, but you never have to pick it"));
		return Out;
	}

	Add(TEXT("Target"), ReachName(Skill));
	if (Skill.Kind == ESkillKind::Damage)
	{
		const int32 Extra = ExtraHits(Actor, Skill), Low = Skill.Hits + Extra, High = Low + Skill.BonusHits;
		const bool bEach = Skill.Target == ETarget::AllEnemies;
		FString Hits = High == 1 ? FString(bEach ? TEXT("1 on each enemy") : TEXT("1")) : High > Low
			? FString::Printf(TEXT("%d to %d (%d extra, %d%% chance each)"), Low, High, Skill.BonusHits, Percent(Unit.Def->AGI / (Unit.Def->AGI + 200.f)))
			: FString::Printf(TEXT("%d%s"), Low, bEach ? TEXT(" on each enemy") : TEXT(""));
		if (Skill.Target == ETarget::RandomEnemies) { Hits += TEXT(". Each hit picks an enemy at random"); }
		if (Unit.Has(EStatus::Overcharge) && Extra > 0) { Hits += TEXT(" with Overcharge"); }
		Add(TEXT("Hits"), Hits);

		const float Power = PowerOf(Actor, Skill);
		FString Strength = Short(Power) + (High == 1 ? FString() : High > Low
			? FString::Printf(TEXT(" per hit, %s to %s in total"), *Short(Power * Low), *Short(Power * High)) : FString::Printf(TEXT(" per hit, %s in total"), *Short(Power * Low)));
		if (!FMath::IsNearlyEqual(Power, Skill.Power, 0.005f)) { Strength += FString::Printf(TEXT(" (normally %s)"), *Short(Skill.Power)); }
		Add(TEXT("Power"), Strength);

		if (Has(TEXT("kindle")))      { Add(TEXT("Kindle"), FString::Printf(TEXT("+%s Power per charge, uses up all charges"), *Short(Value(TEXT("kindle"))))); }
		if (Has(TEXT("kindlekeep")))  { Add(TEXT("Kindle"), FString::Printf(TEXT("+%s Power per charge, keeps the charges"), *Short(Value(TEXT("kindlekeep"))))); }
		if (Has(TEXT("lowhp")))       { Add(TEXT("Bonus"), FString::Printf(TEXT("+%s Power while below 25%% HP"), *Short(Value(TEXT("lowhp"))))); }
		if (Has(TEXT("blocks")))
		{
			Add(TEXT("Bonus"), FString::Printf(TEXT("+%s Power per attack blocked this battle%s"), *Short(Value(TEXT("blocks"))), Has(TEXT("blocksmax")) ? *FString::Printf(TEXT(", up to +%s"), *Short(Value(TEXT("blocksmax")))) : TEXT("")));
		}
		if (Has(TEXT("vsburn")))      { Add(TEXT("Bonus"), FString::Printf(TEXT("+%s Power on burning targets"), *Short(Value(TEXT("vsburn"))))); }
		if (Has(TEXT("cheapshot")))   { Add(TEXT("Bonus"), FString::Printf(TEXT("x%s damage on a sleeping, confused or charmed target"), *FString::SanitizeFloat(Value(TEXT("cheapshot"), 2.f), 0))); }
		if (Has(TEXT("critup")))      { Add(TEXT("Crit"), FString::Printf(TEXT("+%d%% crit chance, past the usual limit"), Percent(Value(TEXT("critup"))))); }
		if (Has(TEXT("brittlecrit"))) { Add(TEXT("Crit"), TEXT("always, if the target is Brittle")); }
		if (Unit.Def->Mechanic == TEXT("twinblood") && (Skill.Type == EDmg::Light || Skill.Type == EDmg::Dark))
		{
			Add(TEXT("Bonus"), FString::Printf(TEXT("+%d%% Power right after a %s skill"), Percent(Db->Tuning.TwinBlood), Skill.Type == EDmg::Light ? TEXT("Dark") : TEXT("Light")));
		}
	}
	if (Skill.Kind == ESkillKind::Heal && !Has(TEXT("revive")))
	{
		const float More = 1.f + Unit.Def->Mod(TEXT("p_heal"));
		const float Share = Value(TEXT("healpct"), 0.f) * More, Flat = Skill.Power * Unit.Def->MAG * Db->Tuning.HealScale * More;
		if (Has(TEXT("fullheal")))  { Add(TEXT("Heals"), TEXT("ALL HP"), EMood::Good); }
		else if (Share + Flat > 0.f)
		{
			Add(TEXT("Heals"), Flat > 0.f ? FString::Printf(TEXT("%d%% of max HP + %d from Magic"), Percent(Share), FMath::RoundToInt(Flat)) : FString::Printf(TEXT("%d%% of max HP"), Percent(Share)), EMood::Good);
		}
	}
	if (Has(TEXT("revive")))      { Add(TEXT("Revives"), FString::Printf(TEXT("back on their feet with %d%% HP"), Percent(Value(TEXT("revive")))), EMood::Good); }

	// Statuses: good ones are buffs, bad ones have a chance.
	for (const FStatusApply& Apply : Skill.Statuses)
	{
		const bool bBad = Combat::IsBad(Apply.Status);
		const int32 Turns = Apply.Status == EStatus::Poison ? 5 : Apply.Turns > 0 ? Apply.Turns : Combat::DefaultTurns(Apply.Status);
		TArray<FString> Facts;
		if (bBad)                                { Facts.Add(FString::Printf(TEXT("%d%% chance"), Percent(Apply.Chance >= 1.f ? 1.f : Units.IsValidIndex(Target) ? StatusChance(Actor, Target, Apply) : Apply.Chance))); }
		if (bBad && Apply.Stacks > 1)            { Facts.Add(FString::Printf(TEXT("%d stacks"), Apply.Stacks)); }
		if (Turns > 0)                           { Facts.Add(FString::Printf(TEXT("%d turn%s"), Turns, Turns == 1 ? TEXT("") : TEXT("s"))); }
		if (Combat::IsControl(Apply.Status))     { Facts.Last() += TEXT(" (boss 1)"); }
		const FString Before = Facts.Num() > 0 ? FString::Join(Facts, TEXT(", ")) + TEXT(": ") : FString();
		Add(Combat::StatusName(Apply.Status), Before + StatusText(Actor, Apply), bBad ? EMood::Bad : EMood::Good);
	}
	if (Has(TEXT("unbreakable"))) { Add(TEXT("Unbreakable"), FString::Printf(TEXT("%d turns: the user can't drop below 1 HP"), Combat::DefaultTurns(EStatus::Unbreakable)), EMood::Good); }
	if (Has(TEXT("cover")))       { Add(TEXT("Cover"), TEXT("the user takes every hit aimed at that ally until the user's next turn"), EMood::Good); }
	if (Has(TEXT("cleanse")))     { Add(TEXT("Cures"), TEXT("removes all bad statuses"), EMood::Good); }
	if (Has(TEXT("regenlowest"))) { Add(TEXT("Regen"), TEXT("if it lands, the ally with the lowest HP heals each turn, 3 turns"), EMood::Good); }
	if (Has(TEXT("lifesteal")))   { Add(TEXT("Drains"), FString::Printf(TEXT("heals the user for %d%% of the damage"), Percent(Value(TEXT("lifesteal")))), EMood::Good); }
	if (Has(TEXT("killpoise")))   { Add(TEXT("Poise"), TEXT("if it defeats the target"), EMood::Good); }
	if (Has(TEXT("focusall")))    { Add(TEXT("Focus"), FString::Printf(TEXT("+%d for the whole party"), Whole(TEXT("focusall"))), EMood::Good); }
	if (Has(TEXT("stealfocus")))  { Add(TEXT("Focus"), FString::Printf(TEXT("-%d for each target"), Whole(TEXT("stealfocus"))), EMood::Bad); }
	if (Has(TEXT("flickerall")))  { Add(TEXT("Edge"), FString::Printf(TEXT("every other ally gets %d flickering on their next turn"), Whole(TEXT("flickerall"))), EMood::Good); }
	if (Has(TEXT("flicker")))     { Add(TEXT("Edge"), FString::Printf(TEXT("+%d flickering, right now"), Whole(TEXT("flicker"))), EMood::Good); }
	if (Has(TEXT("nextedge")))    { Add(TEXT("Edge"), FString::Printf(TEXT("the user's next turn starts with +%d"), Whole(TEXT("nextedge"))), EMood::Good); }
	if (Has(TEXT("actnext")))     { Add(TEXT("Turn"), FString::Printf(TEXT("that ally acts next. The turn after comes %d later"), Whole(TEXT("actnext"))), EMood::Good); }
	if (Has(TEXT("push")))        { Add(TEXT("Delay"), FString::Printf(TEXT("pushes the next turn back %d (a normal wait is %d)"), Whole(TEXT("push")), Db->Tuning.TurnDelay)); }
	if (Has(TEXT("dispel")))      { Add(TEXT("Removes"), TEXT("the target's Bravery, Protect and Shell")); }
	if (Has(TEXT("guardall")))    { Add(TEXT("Guard"), FString::Printf(TEXT("-%d on each target, weak to it or not"), Whole(TEXT("guardall")))); }
	if (Has(TEXT("brittleguard"))) { Add(TEXT("Guard"), FString::Printf(TEXT("weak hits remove %d more if the target is Brittle"), Whole(TEXT("brittleguard")))); }
	if (Has(TEXT("reveal")))      { Add(TEXT("Shows"), TEXT("everything the target is weak to or resists")); }
	if (Has(TEXT("steal")))       { Add(TEXT("Steals"), FString::Printf(TEXT("%d%% chance of a random item"), Percent(0.4f + Unit.Def->LCK / 400.f)), EMood::Good); }
	if (Has(TEXT("summon")))      { Add(TEXT("Calls"), TEXT("fallen helpers return with full HP")); }
	if (Has(TEXT("endturn")))     { Add(TEXT("Turn"), TEXT("ends the user's turn")); }

	// How this damage type behaves, and what to watch out for.
	if (Skill.Kind == ESkillKind::Damage)
	{
		if (Out.Num() == 3) { Add(TEXT("Extra"), TEXT("no buff and no status, only damage")); }
		if (Has(TEXT("bestof")))  { Add(TEXT("Type"), TEXT("picks the one the target is weaker to")); }
		if (Has(TEXT("usedex")))  { Add(TEXT("Type"), TEXT("a spell that uses Dexterity instead of Magic")); }
		else if (Skill.Type == EDmg::Primordial) { Add(TEXT("Type"), TEXT("always lands. Never weak, blocked, drained or repelled, no crits")); }
		else if (Skill.Type == EDmg::Slash)      { Add(TEXT("Type"), TEXT("a crit also causes Bleed")); }
		else if (Skill.Type == EDmg::Pierce)     { Add(TEXT("Type"), TEXT("ignores 20% of Defense")); }
		else if (Skill.Type == EDmg::Blunt)      { Add(TEXT("Type"), TEXT("a weak hit removes 2 Guard instead of 1")); }
		else if (!Has(TEXT("bestof")))           { Add(TEXT("Type"), TEXT("a spell: can't miss, crits only with Poise")); }
	}
	if (Has(TEXT("hpall")))       { Add(TEXT("Cost"), TEXT("leaves the user at 1 HP, and the damage counts all that lost HP. If it is repelled, the user falls")); }
	if (Has(TEXT("hpcurrent")))   { Add(TEXT("Cost"), FString::Printf(TEXT("also %d%% of the HP the user has now"), Percent(Value(TEXT("hpcurrent"))))); }
	if (Has(TEXT("once")))
	{
		const int32 Limit = Unit.Def->HasMod(TEXT("p_twice")) ? 2 : 1;
		Add(TEXT("Limit"), FString::Printf(TEXT("%s per battle, %d left"), Limit == 2 ? TEXT("twice") : TEXT("once"), FMath::Max(0, Limit - Unit.FinalUses.FindRef(Skill.Id))));
	}
	if (Skill.bBurst)             { Add(TEXT("Burst"), TEXT("costs 3 Focus and never earns Edge")); }
	return Out;
}

void FBattle::Damage(int32 Target, int32 Amount, const FLinearColor& Color, const FString& Prefix, bool bHit)
{
	FCombatant& Victim = Units[Target];
	if (!Victim.Alive())
	{
		return;
	}
	Victim.HP -= Amount;
	AddLog(FString::Printf(TEXT("  %s%s takes %d (%d%% left)"), *Prefix, *Victim.DisplayName, Amount, FMath::Max(0, 100 * Victim.HP / Victim.MaxHP)));
	if (Victim.Has(EStatus::Unbreakable) && Victim.HP < 1)
	{
		Victim.HP = 1;
	}
	// Poison, Burn and Bleed only nudge. Hits shake more when they are weak hits, crits, or take a big share of the HP.
	const float Share = static_cast<float>(Amount) / Victim.MaxHP;
	const float Shake = bHit ? FMath::Min(1.f, 0.35f + (Prefix.Contains(TEXT("WEAK")) ? 0.15f : 0.f) + (Prefix.Contains(TEXT("CRIT")) ? 0.25f : 0.f) + Share) : 0.15f;
	AddPopup(Target, FString::Printf(TEXT("%s%d"), *Prefix, Amount), Color, Shake, bHit && !Victim.bEnemy && Share >= 0.3f);
	if (Victim.HP < 1 && bHit && !Victim.bStandUsed && Victim.Def->HasMod(TEXT("p_stand")))
	{
		Victim.bStandUsed = true;
		Victim.HP = 1;
		AddLog(FString::Printf(TEXT("%s stands their ground!"), *Victim.DisplayName));
		AddPopup(Target, TEXT("STANDS"), ColCrit);
	}
	if (Victim.HP < 1 && Victim.Has(EStatus::Vigil))
	{
		// Vigil: the first ally to fall gets up at once. Then it is over for everyone.
		for (FCombatant& Ally : Units)
		{
			if (Ally.bEnemy == Victim.bEnemy) { Ally.Statuses.Remove(EStatus::Vigil); }
		}
		Victim.Statuses.Reset();
		Victim.HP = FMath::Max(1, FMath::RoundToInt(0.4f * Victim.MaxHP));
		AddLog(FString::Printf(TEXT("Vigil: %s gets up at once!"), *Victim.DisplayName));
		AddPopup(Target, TEXT("GETS UP"), ColHeal);
	}
	if (Victim.HP <= 0)
	{
		Victim.HP = 0;
		Victim.Statuses.Reset();
		Victim.NextFlicker = 0;
		Victim.bBroken = false;
		Victim.Charging.Empty();
		AddLog(FString::Printf(TEXT("%s is defeated."), *Victim.DisplayName));
		AddPopup(Target, TEXT("DOWN"), ColSurge, 1.f, true);
		if (Victim.Def->DeathFocus > 0)
		{
			AddLog(TEXT("The faith inside returns to the people it came from."));
			for (int32 i = 0; i < Units.Num(); ++i)
			{
				if (Units[i].bEnemy != Victim.bEnemy && Units[i].Active())
				{
					Units[i].Focus = FMath::Min(Db->Tuning.MaxFocus, Units[i].Focus + Victim.Def->DeathFocus);
					AddPopup(i, FString::Printf(TEXT("+%d FOCUS"), Victim.Def->DeathFocus), ColCrit);
				}
			}
		}
		if (!Victim.bEnemy)
		{
			++Stats.PartyKOs;
		}
	}
	CheckPhase(Target);
	CheckGrimResolve(Target);
}

void FBattle::RemoveGuard(int32 Target, int32 Shields)
{
	FCombatant& Victim = Units[Target];
	if (Victim.MaxGuard <= 0 || Victim.bBroken || !Victim.Alive())
	{
		return;
	}
	Victim.Guard -= Shields;
	if (Victim.Guard <= 0)
	{
		Victim.Guard = 0;
		Victim.bBroken = true;
		Victim.Charging.Empty();   // a Break interrupts a telegraphed attack and strips Empower
		Victim.Statuses.Remove(EStatus::Empower);
		Victim.NextAt += Db->Tuning.BreakPush * 100.0 / SpeedOf(Victim);
		++Stats.Breaks;
		AddLog(FString::Printf(TEXT("BREAK! %s is staggered."), *Victim.DisplayName));
		AddPopup(Target, TEXT("BREAK!"), ColSurge, 1.f, true);
	}
}

void FBattle::TryPoise(int32 UnitIndex)
{
	FCombatant& Unit = Units[UnitIndex];
	if (!Unit.Alive() || !Unit.CanPoise() || Unit.Has(EStatus::Poise) || Unit.Has(EStatus::Curse))
	{
		return;
	}
	if (Rng.FRand() < Db->Tuning.PoiseChance)
	{
		FStatusState Poise;
		Poise.Turns = Db->Tuning.PoiseMaxTurns;
		Unit.Statuses.Add(EStatus::Poise, Poise);
		if (!Unit.bEnemy)
		{
			++Stats.Poises;
		}
		AddLog(FString::Printf(TEXT("%s gains Poise."), *Unit.DisplayName));
		AddPopup(UnitIndex, TEXT("POISE"), ColCrit);
	}
}

void FBattle::Heal(int32 Caster, int32 Target, const FSkillDef& Skill)
{
	FCombatant& Unit = Units[Target];
	if (Skill.Has(TEXT("revive")))
	{
		if (!Unit.Alive())
		{
			Unit.HP = FMath::Max(1, FMath::RoundToInt(Skill.Value(TEXT("revive")) * Unit.MaxHP));
			Unit.NextAt = Now + EffectiveDelay(Unit, 50);
			AddLog(FString::Printf(TEXT("%s is back on their feet!"), *Unit.DisplayName));
			AddPopup(Target, TEXT("REVIVED"), ColHeal);
			AddFx(Target, EFxKind::Heal);
		}
		return;
	}
	if (!Unit.Alive())
	{
		return;
	}
	float Amount = Skill.Value(TEXT("healpct")) * Unit.MaxHP + Skill.Power * Units[Caster].Def->MAG * Db->Tuning.HealScale;
	if (Skill.Has(TEXT("fullheal")))
	{
		Amount = static_cast<float>(Unit.MaxHP);
	}
	Amount *= 1.f + Units[Caster].Def->Mod(TEXT("p_heal")) + (Unit.HP < 0.3f * Unit.MaxHP ? Units[Caster].Def->Mod(TEXT("p_heallow")) : 0.f);
	if (Unit.Has(EStatus::Curse))
	{
		Amount *= 0.5f;
	}
	if (Amount > 0.f)
	{
		const int32 Healed = FMath::Min(Unit.MaxHP - Unit.HP, FMath::RoundToInt(Amount));
		Unit.HP += Healed;
		AddPopup(Target, FString::Printf(TEXT("+%d"), Healed), ColHeal);
	}
	AddFx(Target, EFxKind::Heal);
	if (Skill.Has(TEXT("cleanse")))
	{
		RemoveBadStatuses(Target);
	}
	for (const FStatusApply& Apply : Skill.Statuses)
	{
		TryApplyStatus(Caster, Target, Apply);
	}
}

void FBattle::RemoveBadStatuses(int32 Target)
{
	TArray<EStatus> Running;
	Units[Target].Statuses.GetKeys(Running);
	for (EStatus Status : Running)
	{
		if (Combat::IsBad(Status))
		{
			Units[Target].Statuses.Remove(Status);
		}
	}
	AddPopup(Target, TEXT("CLEANSED"), ColHeal);
}

/** Luck and the target's resistance change the written chance. */
float FBattle::StatusChance(int32 Caster, int32 Target, const FStatusApply& Apply) const
{
	const FUnitDef& Source = *Units[Caster].Def;
	return FMath::Clamp(Apply.Chance * (1.f + Source.Mod(TEXT("p_status"))) * (1.f + (0.5f * Source.LCK - StatusResistOf(Units[Target])) / 100.f), 0.05f, 0.95f);
}

bool FBattle::TryApplyStatus(int32 Caster, int32 Target, const FStatusApply& Apply)
{
	FCombatant& Unit = Units[Target];
	const FCombatant& Source = Units[Caster];
	const EStatus Status = Apply.Status;
	if (!Unit.Alive() || Status == EStatus::Count)
	{
		return false;
	}

	if (Combat::IsBad(Status))
	{
		if (Apply.Chance < 1.f)
		{
			if (Rng.FRand() >= StatusChance(Caster, Target, Apply))
			{
				return false;
			}
		}
		if (Unit.Has(EStatus::Veil))
		{
			Unit.Statuses.Remove(EStatus::Veil);
			AddPopup(Target, TEXT("VEIL"), ColInfo);
			return false;
		}
		if (Combat::IsControl(Status))
		{
			if (Unit.ControlImmune.Contains(Status) || (Unit.Def->bBoss && (Status == EStatus::Charm || Status == EStatus::Confusion)))
			{
				AddPopup(Target, TEXT("RESIST"), ColInfo);
				return false;
			}
			for (EStatus Other : { EStatus::Silence, EStatus::Sleep, EStatus::Confusion, EStatus::Charm, EStatus::Fear })
			{
				Unit.Statuses.Remove(Other);   // only one control effect at a time
			}
		}
	}

	int32 Turns = Apply.Turns > 0 ? Apply.Turns : Combat::DefaultTurns(Status);
	if (Status == EStatus::Poise)
	{
		Turns = Db->Tuning.PoiseMaxTurns;
	}
	if (Status == EStatus::Poison)
	{
		Turns = Unit.bEnemy ? 5 : -1;   // the party keeps Poison until cured
	}
	if (Unit.Def->bBoss && (Status == EStatus::Sleep || Status == EStatus::Fear || Status == EStatus::Silence))
	{
		Turns = 1;
	}
	if (Combat::IsControl(Status) && Unit.Def->HasMod(TEXT("p_clear")))
	{
		Turns = FMath::Max(1, Turns - 1);
	}

	// Opposites cancel.
	auto Cancel = [&Unit](EStatus Other) { Unit.Statuses.Remove(Other); };
	switch (Status)
	{
	case EStatus::Haste:   Cancel(EStatus::Chill); break;
	case EStatus::Chill:   Cancel(EStatus::Haste); break;
	case EStatus::Bravery: Cancel(EStatus::Weaken); break;
	case EStatus::Weaken:  Cancel(EStatus::Bravery); break;
	case EStatus::Brittle: Cancel(EStatus::Protect); Cancel(EStatus::Shell); break;
	case EStatus::Protect:
	case EStatus::Shell:   Cancel(EStatus::Brittle); break;
	default: break;
	}

	const float Value = Apply.Value > 0.f ? Apply.Value
		: Status == EStatus::Ward ? 0.2f * Source.MaxHP
		: Status == EStatus::Regen ? FMath::Max(0.05f, Source.Def->Mod(TEXT("p_regen")))   // Resonance
		: Status == EStatus::Bleed ? static_cast<float>(Source.Def->STR)
		: static_cast<float>(Source.Def->MAG);

	if (FStatusState* Existing = Unit.Statuses.Find(Status))
	{
		Existing->Turns = Turns;
		Existing->Stacks = FMath::Min(Combat::MaxStacks(Status), Existing->Stacks + Apply.Stacks);
		Existing->Value = FMath::Max(Existing->Value, Value);
	}
	else
	{
		FStatusState State;
		State.Turns = Turns;
		State.Stacks = FMath::Min(Combat::MaxStacks(Status), Apply.Stacks);
		State.Value = Value;
		Unit.Statuses.Add(Status, State);
	}
	AddPopup(Target, FString(Combat::StatusName(Status)).ToUpper(), Combat::IsBad(Status) ? ColBad : ColHeal);
	return true;
}

void FBattle::UseItem(int32 Actor, int32 ItemIndex, int32 Target)
{
	if (!ItemCounts.IsValidIndex(ItemIndex) || ItemCounts[ItemIndex] <= 0)
	{
		AddLog(TEXT("No items of that kind left."));
		return;
	}
	const FItemDef& Item = Db->Items[ItemIndex];
	if (!Units.IsValidIndex(Target))
	{
		Target = Actor;
	}
	FCombatant& Unit = Units[Target];
	--ItemCounts[ItemIndex];
	++Stats.Items;
	AddLog(FString::Printf(TEXT("%s uses %s on %s."), *Units[Actor].DisplayName, *Item.Name, *Unit.DisplayName));
	if (Item.Effect == TEXT("healpct") && Unit.Alive())
	{
		const int32 Healed = FMath::Min(Unit.MaxHP - Unit.HP, FMath::RoundToInt(Item.Amount * Unit.MaxHP));
		Unit.HP += Healed;
		AddPopup(Target, FString::Printf(TEXT("+%d"), Healed), ColHeal);
	}
	else if (Item.Effect == TEXT("sp") && Unit.Alive())
	{
		const int32 Gain = FMath::Min(Unit.MaxSP - Unit.SP, Item.SPFor(Unit.MaxSP));
		Unit.SP += Gain;
		AddPopup(Target, FString::Printf(TEXT("+%d SP"), Gain), ColInfo);
	}
	else if (Item.Effect == TEXT("cleanse") && Unit.Alive())
	{
		RemoveBadStatuses(Target);
	}
	else if (Item.Effect == TEXT("revive") && !Unit.Alive())
	{
		Unit.HP = FMath::Max(1, FMath::RoundToInt(Item.Amount * Unit.MaxHP));
		Unit.NextAt = Now + EffectiveDelay(Unit, 50);
		AddPopup(Target, TEXT("REVIVED"), ColHeal);
	}
}

// =============================================================================================
// Questions from the screen
// =============================================================================================

float FBattle::SpeedOf(const FCombatant& Unit) const
{
	float Speed = Unit.Def->SPD + 0.1f * Unit.Def->AGI;
	Speed *= 1.f + Unit.Def->Mod(TEXT("p_speed"));
	if (Unit.Has(EStatus::Chill)) { Speed *= 0.7f; }
	if (Unit.Has(EStatus::Haste)) { Speed *= 1.3f; }
	return Speed;
}

float FBattle::EvadeOf(const FCombatant& Unit) const
{
	if (Unit.Has(EStatus::Sleep))
	{
		return 0.f;
	}
	const FTuning& T = Db->Tuning;
	const float Evade = FMath::Max(0.f, 0.00125f * Unit.Def->DEX + 0.00175f * Unit.Def->AGI + Unit.Def->Mod(TEXT("p_evade")) + (Unit.Has(EStatus::EvadeUp) ? Unit.Statuses[EStatus::EvadeUp].Value : 0.f) - (Unit.Has(EStatus::Unsteady) ? 0.2f : 0.f));
	if (Unit.Has(EStatus::Poise))
	{
		return FMath::Min(Evade + T.PoiseEvade, T.EvadeCapPoise);
	}
	return FMath::Min(Evade, T.EvadeCap);
}

float FBattle::CritOf(const FCombatant& Unit) const
{
	const FTuning& T = Db->Tuning;
	return FMath::Min(T.BaseCrit + 0.00125f * Unit.Def->LCK + (Unit.Has(EStatus::Keen) ? 0.2f : 0.f), T.CritCap);
}

TArray<int32> FBattle::TargetsFor(int32 Actor, ETarget Mode) const
{
	TArray<int32> Out;
	const bool bEnemySide = Units[Actor].bEnemy;
	for (int32 i = 0; i < Units.Num(); ++i)
	{
		const FCombatant& Unit = Units[i];
		switch (Mode)
		{
		case ETarget::Enemy:
		case ETarget::AllEnemies:
		case ETarget::RandomEnemies:
			if (Unit.bEnemy != bEnemySide && Unit.Active()) { Out.Add(i); }
			break;
		case ETarget::Ally:
		case ETarget::AllAllies:
			if (Unit.bEnemy == bEnemySide && Unit.Active()) { Out.Add(i); }
			break;
		case ETarget::OtherAlly:
			if (i != Actor && Unit.bEnemy == bEnemySide && Unit.Active()) { Out.Add(i); }
			break;
		case ETarget::Self:
			if (i == Actor) { Out.Add(i); }
			break;
		case ETarget::FallenAlly:
			if (Unit.bEnemy == bEnemySide && !Unit.Alive() && !Unit.bReserve) { Out.Add(i); }
			break;
		}
	}
	return Out;
}

bool FBattle::CanUseSkill(int32 Actor, const FSkillDef& Skill, FString* OutWhy) const
{
	const FCombatant& Unit = Units[Actor];
	auto Fail = [OutWhy](const TCHAR* Why) { if (OutWhy) { *OutWhy = Why; } return false; };
	if (Unit.Has(EStatus::Silence) && Skill.Id != TEXT("attack"))       return Fail(TEXT("Silenced"));
	if (Skill.Kind == ESkillKind::Passive)                               return Fail(TEXT("Always on"));
	if (Skill.bBurst && Unit.Has(EStatus::Fear))                         return Fail(TEXT("Afraid"));
	if (Unit.SP < SPCost(Actor, Skill))                                         return Fail(TEXT("Not enough SP"));
	if (Unit.Focus < Skill.FocusCost)                                    return Fail(TEXT("Not enough Focus"));
	const int32* Used = Skill.Has(TEXT("once")) ? Unit.FinalUses.Find(Skill.Id) : nullptr;
	if (Used && *Used >= (Unit.Def->HasMod(TEXT("p_twice")) ? 2 : 1))    return Fail(TEXT("Used up"));
	if (TargetsFor(Actor, Skill.Target).Num() == 0)                      return Fail(TEXT("No target"));
	return true;
}

int32 FBattle::ActionDelay(const FActionChoice& Choice) const
{
	switch (Choice.Type)
	{
	case EActionType::Defend: return Db->Tuning.DefendDelay;
	case EActionType::Pass:   return Db->Tuning.PassDelay;
	case EActionType::Swap:   return 0;
	default:                  return Db->Tuning.TurnDelay;
	}
}

TArray<int32> FBattle::PredictTimeline(int32 Count, int32 PreviewDelay) const
{
	struct FSlot { double Time; int32 Unit; };
	TArray<FSlot> Queue;
	TArray<int32> Order;
	for (int32 i = 0; i < Units.Num(); ++i)
	{
		if (!Units[i].Active())
		{
			continue;
		}
		double Time = Units[i].NextAt;
		if (i == Current && Result == EBattleResult::Ongoing)
		{
			Order.Add(i);   // acting now
			if (bTurnActive)
			{
				Time = Now + EffectiveDelay(Units[i], PreviewTurnDelay(PreviewDelay >= 0 ? PreviewDelay : Db->Tuning.TurnDelay));
			}
		}
		Queue.Add({ Time, i });
	}
	while (Order.Num() < Count && Queue.Num() > 0)
	{
		int32 Best = 0;
		for (int32 q = 1; q < Queue.Num(); ++q)
		{
			if (Queue[q].Time < Queue[Best].Time)
			{
				Best = q;
			}
		}
		Order.Add(Queue[Best].Unit);
		Queue[Best].Time += EffectiveDelay(Units[Queue[Best].Unit], Db->Tuning.TurnDelay);
	}
	return Order;
}

// =============================================================================================
// AI: enemies always, party members in auto-battle
// =============================================================================================

int32 FBattle::PickWeighted(const TArray<int32>& Options, const TArray<float>& Weights)
{
	float Total = 0.f;
	for (float Weight : Weights) { Total += Weight; }
	float Roll = Rng.FRand() * Total;
	for (int32 i = 0; i < Options.Num(); ++i)
	{
		Roll -= Weights[i];
		if (Roll <= 0.f)
		{
			return Options[i];
		}
	}
	return Options.Num() > 0 ? Options.Last() : INDEX_NONE;
}

int32 FBattle::BestTarget(int32 Actor, const FSkillDef& Skill, const TArray<int32>& Options, float* OutScore)
{
	// Prefer weaknesses (known ones, or all of them if the AI is allowed to know), then low HP.
	const bool bKnows = Units[Actor].bEnemy || Db->Tuning.bAutoKnowsWeaknesses;
	const EDmg Type = Skill.Type == EDmg::None ? Units[Actor].Def->Weapon : Skill.Type;
	int32 Best = INDEX_NONE;
	float BestScore = -1.f;
	for (int32 Index : Options)
	{
		const FCombatant& Unit = Units[Index];
		float Affinity = (bKnows || Unit.Known.Contains(Type)) ? Unit.AffinityOf(Type) : 1.f;
		if (Affinity < 0.f) { Affinity = -1.f; }
		const float Score = Affinity * 10.f + (1.f - static_cast<float>(Unit.HP) / Unit.MaxHP) * 3.f + (Unit.bBroken ? 4.f : 0.f) + Rng.FRand();
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = Index;
		}
	}
	if (OutScore) { *OutScore = BestScore; }
	return Best;
}

FActionChoice FBattle::ChooseAI(int32 Actor)
{
	FCombatant& Unit = Units[Actor];
	FActionChoice Choice;
	Choice.Type = EActionType::Attack;

	if (Unit.bEnemy)
	{
		TArray<int32> Options;
		TArray<float> Weights;
		const TArray<FString>& Moves = Unit.Skills();
		for (int32 i = 0; i < Moves.Num(); ++i)
		{
			const FSkillDef* Skill = Db->Skill(Moves[i]);
			const int32* Uses = Skill ? SkillUses.Find(Skill->Id) : nullptr;
			const bool bTired = Uses && *Uses >= Db->Tuning.MaxSameSkill;                      // no skill more than twice per turn
			const bool bPointless = Skill && ((Skill->bTelegraph && !Unit.Charging.IsEmpty())       // already charging
				|| (Skill->Has(TEXT("summon")) && Helpers(Actor) > 0)
				|| (Skill->Has(TEXT("lastedge")) && Solid + Flicker > 1)                       // big buffs end the turn, so the player can answer
				|| (Skill->Target == ETarget::Self && Skill->Statuses.Num() > 0 && Unit.Has(Skill->Statuses[0].Status)));
			if (Skill && !bTired && !bPointless && CanUseSkill(Actor, *Skill))
			{
				Options.Add(i);
				Weights.Add(Unit.SkillWeights().IsValidIndex(i) ? Unit.SkillWeights()[i] : 1.f);
			}
		}
		if (Options.Num() == 0)
		{
			Choice.Target = BestTarget(Actor, BasicAttack(Actor), TargetsFor(Actor, ETarget::Enemy));
			return Choice;
		}
		const FSkillDef* Skill = Db->Skill(Moves[PickWeighted(Options, Weights)]);
		if (Skill->bTelegraph && Unit.Def->bBoss)
		{
			Choice.Type = EActionType::Wait;
			Choice.SkillId = Skill->Id;   // announce now, use next turn
			return Choice;
		}
		Choice.Type = EActionType::Skill;
		Choice.SkillId = Skill->Id;
		const TArray<int32> Targets = TargetsFor(Actor, Skill->Target);
		if (Skill->Target == ETarget::Enemy)
		{
			// 60% of the time, go for a known weakness.
			Choice.Target = Rng.FRand() < 0.6f ? BestTarget(Actor, *Skill, Targets) : Targets[Rng.RandRange(0, Targets.Num() - 1)];
		}
		else if (Targets.Num() > 0)
		{
			Choice.Target = Targets[0];
		}
		return Choice;
	}

	// ---- Party auto-battle: revive, heal, brace for a big attack, Burst, best attack, or pass.
	int32 Hurt = INDEX_NONE, HurtCount = 0;
	const float HurtBelow = Db->Tuning.bAutoKnowsWeaknesses ? Db->Tuning.AIHealAt : 0.4f;
	for (int32 Index : TargetsFor(Actor, ETarget::Ally))
	{
		HurtCount += Units[Index].HP < HurtBelow * Units[Index].MaxHP ? 1 : 0;
		if (Units[Index].HP < HurtBelow * Units[Index].MaxHP && (Hurt == INDEX_NONE || Units[Index].HP < Units[Hurt].HP))
		{
			Hurt = Index;
		}
	}
	TArray<const FSkillDef*> Usable;
	for (const FString& Id : Unit.Def->Skills)
	{
		const FSkillDef* Skill = Db->Skill(Id);
		if (Skill && CanUseSkill(Actor, *Skill))
		{
			Usable.Add(Skill);
		}
	}
	// Two or more hurt: group heals first.
	Usable.StableSort([HurtCount](const FSkillDef& A, const FSkillDef& B) { return (A.Target == ETarget::AllAllies) == (HurtCount >= 2) && (B.Target == ETarget::AllAllies) != (HurtCount >= 2); });
	for (const FSkillDef* Skill : Usable)
	{
		const bool bHeals = Hurt != INDEX_NONE && Skill->Kind == ESkillKind::Heal && Skill->Has(TEXT("healpct")) && (Skill->Target != ETarget::Self || Hurt == Actor);
		if (Skill->Has(TEXT("revive")) || bHeals)
		{
			Choice.Type = EActionType::Skill;
			Choice.SkillId = Skill->Id;
			Choice.Target = bHeals ? Hurt : TargetsFor(Actor, ETarget::FallenAlly)[0];
			return Choice;
		}
	}
	if (!Unit.Def->bGuest && ChooseItem(Actor, Choice))   // a guest brings nothing and takes nothing
	{
		return Choice;
	}
	FActionChoice Best;
	const float Score = BestAttack(Actor, Solid > 0, Best);
	const bool bCareful = Db->Tuning.bAutoKnowsWeaknesses;
	if (Db->Tuning.bAITurtle && TurnDelay == 0 && Flicker == 0)
	{
		Choice.Type = EActionType::Defend;
		return Choice;
	}
	if (Db->Tuning.bAICombos && ChooseSetup(Actor, Best, Choice))
	{
		return Choice;
	}
	if (Score <= 0.f)
	{
		// Every attack would be blocked, drained or repelled: give the Edge away, or defend.
		Choice.Type = CanPass(Actor) ? EActionType::Pass : EActionType::Defend;
		return Choice;
	}
	// Brace for an attack that would knock this unit out, but only if defending saves it: a turn spent dying anyway is wasted.
	const float Threat = bCareful && Db->Tuning.AIBrace > 0.f ? ThreatTo(Actor) : 0.f;
	if (Db->Tuning.AIBrace * Threat > Unit.HP && 1.05f * Db->Tuning.DefendDamage * Threat < Unit.HP && !WouldBreakThreat(Actor, Best))
	{
		Choice.Type = EActionType::Defend;   // a big attack is coming first: brace
		return Choice;
	}
	if (bCareful && !bSwapped && !Unit.Def->bGuest)
	{
		// Bring in a reserve who has a much better answer. Healers stay.
		const bool bHealer = Unit.Def->Skills.ContainsByPredicate([this](const FString& Id) { const FSkillDef* Skill = Db->Skill(Id); return Skill && Skill->Has(TEXT("revive")); });
		for (int32 i = 0; i < Units.Num() && !bHealer; ++i)
		{
			FActionChoice Ignored;
			if (!Units[i].bEnemy && Units[i].bReserve && Units[i].HP > 0.5f * Units[i].MaxHP && BestAttack(i, Solid > 0, Ignored) > Db->Tuning.AISwap * Score)
			{
				Choice.Type = EActionType::Swap;
				Choice.SwapWith = i;
				return Choice;
			}
		}
	}
	const FSkillDef* Burst = Db->Skill(Unit.Def->BurstSkill);
	if (Burst && CanUseSkill(Actor, *Burst) && Rng.FRand() < 0.6f)
	{
		int32 Target = INDEX_NONE;
		if (Burst->Kind != ESkillKind::Damage || ScoreAttack(Actor, *Burst, false, Target) > Score)
		{
			Choice.Type = EActionType::Skill;
			Choice.SkillId = Burst->Id;
			Choice.Target = Target;
			return Choice;
		}
	}
	if (CanPass(Actor))
	{
		// Pass when the next ally would use one flickering action much better than this unit uses its turn.
		FActionChoice Ignored;
		if (BestAttack(NextAlly(Actor), false, Ignored) > 1.6f * Score)
		{
			Choice.Type = EActionType::Pass;
			return Choice;
		}
	}
	return Best;
}

/** Party auto-battle: revive a fallen ally, save one who is nearly down, or refill SP. */
bool FBattle::ChooseItem(int32 Actor, FActionChoice& OutChoice) const
{
	const float Danger = Db->Tuning.bAutoKnowsWeaknesses ? Db->Tuning.AIItemAt : 0.25f;
	for (int32 i = 0; i < Db->Items.Num(); ++i)
	{
		if (!ItemCounts.IsValidIndex(i) || ItemCounts[i] <= 0)
		{
			continue;
		}
		const FString& Effect = Db->Items[i].Effect;
		int32 Target = INDEX_NONE;
		if (Effect == TEXT("revive"))
		{
			const TArray<int32> Fallen = TargetsFor(Actor, ETarget::FallenAlly);
			Target = Fallen.Num() > 0 ? Fallen[0] : INDEX_NONE;
		}
		else if (Effect == TEXT("healpct"))
		{
			float Lowest = Danger;
			for (int32 Index : TargetsFor(Actor, ETarget::Ally))
			{
				const float Share = static_cast<float>(Units[Index].HP) / Units[Index].MaxHP;
				if (Share < Lowest) { Lowest = Share; Target = Index; }
			}
		}
		else if (Effect == TEXT("sp") && Units[Actor].MaxSP > 0 && Units[Actor].SP < 0.15f * Units[Actor].MaxSP)
		{
			Target = Actor;
		}
		if (Target != INDEX_NONE)
		{
			OutChoice.Type = EActionType::Item;
			OutChoice.Item = i;
			OutChoice.Target = Target;
			return true;
		}
	}
	return false;
}

/** The combo test player: get the big buffs up first, but only in fights long enough to pay for them. */
bool FBattle::ChooseSetup(int32 Actor, const FActionChoice& Best, FActionChoice& OutChoice) const
{
	const FCombatant& Unit = Units[Actor];
	const bool bBigFight = Units.ContainsByPredicate([](const FCombatant& Foe) { return Foe.bEnemy && Foe.Active() && (Foe.Def->bBoss || Foe.Def->bElite) && Foe.HP * 5 > Foe.MaxHP; });
	const FSkillDef* Next = Db->Skill(Best.SkillId);
	const TArray<int32> Allies = TargetsFor(Actor, ETarget::AllAllies);
	for (const FString& Id : Unit.Def->Skills)
	{
		const FSkillDef* Skill = Db->Skill(Id);
		if (!bBigFight || !Skill || !CanUseSkill(Actor, *Skill))
		{
			continue;
		}
		bool bUse = false;
		int32 Target = Actor;
		const EStatus Gives = Skill->Statuses.Num() > 0 ? Skill->Statuses[0].Status : EStatus::Count;
		int32 Have = 0, Hurt = 0;
		for (int32 Index : Allies)
		{
			Have += Units[Index].Has(Gives) ? 1 : 0;
			Hurt += Units[Index].HP < 0.7f * Units[Index].MaxHP ? 1 : 0;
		}
		if (Gives == EStatus::Unraveled)
		{
			// Open the way for Nothing Left against an enemy that would block, drain or repel it.
			const FCombatant* Finisher = Units.FindByPredicate([this](const FCombatant& Ally)
			{
				return !Ally.bEnemy && Ally.Alive() && Ally.Def->Skills.ContainsByPredicate([this, &Ally](const FString& AllyId) { const FSkillDef* Final = Db->Skill(AllyId); return Final && Final->Has(TEXT("hpall")) && !Ally.FinalUses.Contains(AllyId); });
			});
			for (int32 Foe : TargetsFor(Actor, ETarget::Enemy))
			{
				if (Finisher && !Units[Foe].Has(Gives) && (Units[Foe].Def->bBoss || Units[Foe].Def->bElite) && Units[Foe].AffinityOf(EDmg::Dark) < 0.01f) { bUse = true; Target = Foe; }
			}
		}
		else if (Skill->Has(TEXT("actnext")))
		{
			float Top = 0.f;
			for (int32 Index : TargetsFor(Actor, ETarget::OtherAlly))
			{
				FActionChoice Ignored;
				const float Value = BestAttack(Index, true, Ignored);
				if (Units[Index].NextAt > Now + 40.0 && Value > Top) { Top = Value; Target = Index; bUse = true; }
			}
		}
		else if (Gives == EStatus::Oath)  { bUse = Have == 0; }
		else if (Gives == EStatus::Vigil) { bUse = Have == 0 && Hurt > 0; }
		else if (Skill->Has(TEXT("flickerall")))
		{
			int32 Without = 0;
			for (int32 Index : Allies) { Without += Index != Actor && Units[Index].NextFlicker == 0 ? 1 : 0; }
			bUse = Without >= 2;
		}
		else if (Skill->Kind == ESkillKind::Buff && Skill->Target == ETarget::Self && Skill->Statuses.Num() > 0 && !Unit.Has(Skill->Statuses[0].Status))
		{
			const EStatus Gain = Skill->Statuses[0].Status;
			bUse = (Gain == EStatus::Overcharge && Next && !Combat::IsPhysical(Next->Type) && Unit.SP >= SPCost(Actor, *Skill) + SPCost(Actor, *Next))
				|| Gain == EStatus::Taunt
				|| (Gain == EStatus::Counter && Unit.Has(EStatus::Taunt));
		}
		if (bUse)
		{
			OutChoice.Type = EActionType::Skill;
			OutChoice.SkillId = Id;
			OutChoice.Target = Target;
			return true;
		}
	}
	return false;
}

/** The biggest hit an empowered or charging enemy could land on this unit before the unit's next turn. */
float FBattle::ThreatTo(int32 Index) const
{
	// Defend comes back sooner. If this unit gets another turn before the attack, it can still act now and brace then.
	const double MyNext = Now + EffectiveDelay(Units[Index], Db->Tuning.DefendDelay);
	float Worst = 0.f;
	for (int32 e = 0; e < Units.Num(); ++e)
	{
		const FCombatant& Foe = Units[e];
		if (!Foe.bEnemy || !Foe.Active() || Foe.bBroken || Foe.NextAt > MyNext || (Foe.Charging.IsEmpty() && !(Db->Tuning.bAIBraceEmpower && Foe.Has(EStatus::Empower))))
		{
			continue;
		}
		for (const FString& Id : Foe.Skills())
		{
			const FSkillDef* Skill = Db->Skill(Id);
			if (!Skill || Skill->Kind != ESkillKind::Damage || (!Foe.Charging.IsEmpty() ? Id != Foe.Charging : Skill->bTelegraph))
			{
				continue;
			}
			// A single-target attack probably hits someone else: only the one drawing attacks, or the last one standing, should brace for it.
			if (Skill->Target == ETarget::Enemy && !Units[Index].Has(EStatus::Taunt) && TargetsFor(e, ETarget::Enemy).Num() > 1)
			{
				continue;
			}
			const EDmg Type = TypeOf(e, Index, *Skill);
			const float Affinity = FMath::Max(0.f, Units[Index].AffinityOf(Type));
			Worst = FMath::Max(Worst, RawDamage(e, Index, *Skill, Type, Skill->Power) * Skill->Hits * (Affinity > 1.01f ? Db->Tuning.WeakMult : Affinity)
				* (Foe.Has(EStatus::Poise) ? Db->Tuning.CritMult : 1.f));
		}
	}
	return Worst;
}

/** Would this attack Break an enemy that is about to unleash something? */
bool FBattle::WouldBreakThreat(int32 Actor, const FActionChoice& Choice) const
{
	if (!Units.IsValidIndex(Choice.Target))
	{
		return false;
	}
	const FCombatant& Foe = Units[Choice.Target];
	const FSkillDef* Found = Choice.Type == EActionType::Skill ? Db->Skill(Choice.SkillId) : nullptr;
	const FSkillDef Skill = Found ? *Found : BasicAttack(Actor);
	const EDmg Type = TypeOf(Actor, Choice.Target, Skill);
	const int32 Shields = Skill.Hits * (Type == EDmg::Blunt ? 2 : 1);
	return (!Foe.Charging.IsEmpty() || Foe.Has(EStatus::Empower)) && Foe.AffinityOf(Type) > 1.01f && Shields >= Foe.Guard;
}

/** Expected value of an attack: damage x hit chance x crit, a bonus for earning a Edge, and a fear of blocks and drains. */
float FBattle::ScoreAttack(int32 Actor, const FSkillDef& Skill, bool bSolid, int32& OutTarget) const
{
	const FTuning& T = Db->Tuning;
	const FCombatant& Unit = Units[Actor];
	// Nothing Left pays its HP first, so Pact counts all of it.
	const float Power = PowerOf(Actor, Skill) * (Skill.Has(TEXT("hpall")) ? (1.f + PactBonus(Unit, 1)) / (1.f + PactBonus(Unit, Unit.HP)) : 1.f);
	const float Hits = Skill.Hits + Skill.BonusHits * Unit.Def->AGI / (Unit.Def->AGI + 200.f);
	const TArray<int32> Foes = TargetsFor(Actor, ETarget::Enemy);

	float Total = 0.f, Top = -1.f;
	bool bBad = false;
	OutTarget = INDEX_NONE;
	for (int32 Foe : Foes)
	{
		const EDmg Type = TypeOf(Actor, Foe, Skill);
		const bool bKnown = T.bAutoKnowsWeaknesses || Units[Foe].Known.Contains(Type);
		const float Affinity = Type == EDmg::Primordial || !bKnown ? 1.f : Units[Foe].AffinityOf(Type);
		if (Affinity <= 0.f || IsRead(Actor, Foe, Skill, Type))
		{
			bBad = true;   // blocked or drained: never aim here, and avoid group attacks
			continue;
		}
		const float Hit = HitChance(Actor, Foe, Type);
		const float Crit = CritChance(Actor, Type, &Skill);
		const bool bWeak = Affinity > 1.01f;
		float Value = RawDamage(Actor, Foe, Skill, Type, Power) * Hits * (bWeak ? T.WeakMult : Affinity) * Hit * (1.f + Crit * (T.CritMult - 1.f));
		Value = FMath::Min(Value, 1.1f * Units[Foe].HP);
		Value *= bSolid && !Skill.bBurst ? 1.f + 0.6f * (bWeak ? Hit : Hit * Crit) : 1.f;
		Value *= bKnown || Type == EDmg::Primordial ? 1.f : 1.f + T.AICurious;   // worth a try: it may be a weakness
		Value *= bWeak && Units[Foe].MaxGuard > 0 && !Units[Foe].bBroken ? 1.2f : 1.f;
		Total += Value;
		if (Value > Top)
		{
			Top = Value;
			OutTarget = Foe;
		}
	}
	float Score = Skill.Target == ETarget::Enemy ? Top : Skill.Target == ETarget::RandomEnemies ? Total / FMath::Max(1, Foes.Num()) : Total;
	Score *= bBad && Skill.Target != ETarget::Enemy ? 0.1f : 1.f;
	return Score;
}

float FBattle::BestAttack(int32 Actor, bool bSolid, FActionChoice& OutChoice) const
{
	const FCombatant& Unit = Units[Actor];
	int32 Target = INDEX_NONE;
	float Best = FMath::Max(0.f, ScoreAttack(Actor, BasicAttack(Actor), bSolid, Target) * 1.05f);   // free, and earns Focus
	OutChoice = FActionChoice();
	OutChoice.Type = EActionType::Attack;
	OutChoice.Target = Target;
	for (const FString& Id : Unit.Def->Skills)
	{
		const FSkillDef* Skill = Db->Skill(Id);
		if (!Skill || Skill->Kind != ESkillKind::Damage || !CanUseSkill(Actor, *Skill))
		{
			continue;
		}
		float Score = ScoreAttack(Actor, *Skill, bSolid, Target);
		Score *= SPCost(Actor, *Skill) > Unit.SP / 2 ? 0.7f : 1.f;                                  // keep some SP
		Score *= Skill->HPCostPct > 0.f && Unit.HP < 0.3f * Unit.MaxHP ? 0.3f : 1.f;        // don't bleed out
		if (Score > Best)
		{
			Best = Score;
			OutChoice.Type = EActionType::Skill;
			OutChoice.SkillId = Skill->Id;
			OutChoice.Target = Target;
		}
	}
	return Best;
}

// =============================================================================================
// Log and popups
// =============================================================================================

void FBattle::AddLog(const FString& Line)
{
	Log.Add(Line);
	if (Log.Num() > 400)
	{
		Log.RemoveAt(0);
	}
}

void FBattle::AddPopup(int32 Unit, const FString& Text, const FLinearColor& Color, float Shake, bool bShakeScreen)
{
	FPopup Popup;
	Popup.Unit = Unit;
	Popup.Text = Text;
	Popup.Color = Color;
	Popup.Shake = Shake;
	Popup.bShakeScreen = bShakeScreen;
	Popups.Add(Popup);
}
