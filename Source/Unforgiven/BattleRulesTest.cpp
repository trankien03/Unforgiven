#include "Battle.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

/**
 * Checks the Edge rules from the GDD on the real combat.json data.
 * Run with: UnrealEditor.exe Unforgiven.uproject -game -nullrhi -RulesTest
 */
int32 FBattle::RulesTest(const FCombatDatabase& InDb, TArray<FString>& Out)
{
	int32 Failures = 0;
	auto Check = [&Out, &Failures](bool bOk, const FString& What)
	{
		Failures += bOk ? 0 : 1;
		Out.Add(FString::Printf(TEXT("%s  %s"), bOk ? TEXT("PASS") : TEXT("FAIL"), *What));
	};

	// Sets up a fight and puts one unit on turn with the given Edge.
	auto Setup = [&InDb](FBattle& B, const TArray<FString>& Party, const TArray<FString>& Enemies, const FString& Actor, int32 InSolid, int32 InFlicker)
	{
		FEncounterDef Fight;
		Fight.Party = Party;
		Fight.Enemies = Enemies;
		B.Start(InDb, Fight, 7, 45);
		B.Current = B.Units.IndexOfByPredicate([&Actor](const FCombatant& U) { return U.Def->Id == Actor; });
		B.Now = 100.0;
		for (FCombatant& U : B.Units) { U.NextAt = 200.0; U.Focus = 5; U.SP = U.MaxSP; }
		B.Solid = InSolid;
		B.Flicker = InFlicker;
		B.bTurnActive = true;
	};
	auto Unit = [](FBattle& B, const FString& Id) -> int32 { return B.Units.IndexOfByPredicate([&Id](const FCombatant& U) { return U.Def->Id == Id; }); };
	auto Use = [](const FString& Skill, int32 Target)
	{
		FActionChoice C;
		C.Type = Skill.IsEmpty() ? EActionType::Attack : EActionType::Skill;
		C.SkillId = Skill;
		C.Target = Target;
		return C;
	};
	auto DelayOf = [](FBattle& B, int32 Index) { return (B.Units[Index].NextAt - B.Now) * B.SpeedOf(B.Units[Index]) / 100.0; };

	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("thornmother") }, TEXT("wren"), 1, 0);
		const int32 Wren = Unit(B, TEXT("wren")), Boss = Unit(B, TEXT("thornmother"));
		B.Execute(Use(TEXT("ember_strike"), Boss));
		Check(B.bTurnActive && B.Solid == 0 && B.Flicker == 1, TEXT("Weakness with 1 solid: gains 1 flickering"));
		B.Execute(Use(TEXT("ember_strike"), Boss));
		Check(!B.bTurnActive, TEXT("Weakness with a flickering one: earns nothing, turn ends"));
		Check(FMath::IsNearlyEqual(DelayOf(B, Wren), 120.0, 0.5), TEXT("Turn delay = 100 + 20 for the flickering one, however many actions"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("thornmother") }, TEXT("wren"), 2, 0);
		int32 Actions = 0;
		while (B.bTurnActive && Actions < 20) { B.Execute(Use(TEXT("ember_strike"), 1)); ++Actions; }
		Check(Actions == 4, FString::Printf(TEXT("2 solid, all weaknesses: 4 actions at most (got %d)"), Actions));
	}
	{
		FBattle B;
		Setup(B, { TEXT("ash") }, { TEXT("spore_cap") }, TEXT("ash"), 3, 1);
		const int32 Cap = Unit(B, TEXT("spore_cap"));
		const double Before = B.Units[Cap].NextAt;
		B.Execute(Use(TEXT("dark_bolt"), Cap));
		Check(B.Solid == 1 && B.Flicker == 0, TEXT("Block: spends 1, loses 2 more, flickering first"));
		Check(FMath::IsNearlyEqual(Before - B.Units[Cap].NextAt, 0.2 * B.EffectiveDelay(B.Units[Cap], 100), 0.01), TEXT("Block: blocker advances 20%"));
		Check(B.Units[Cap].HP == B.Units[Cap].MaxHP, TEXT("Block: no damage"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("ash") }, { TEXT("thornmother") }, TEXT("ash"), 3, 0);
		B.Units[1].HP -= 1000;
		const int32 Before = B.Units[1].HP;
		B.Execute(Use(TEXT("dark_bolt"), 1));
		Check(!B.bTurnActive && B.Units[1].HP > Before && B.Units[1].NextAt < 200.0, TEXT("Drain: loses all, enemy heals and advances"));
		Check(FMath::IsNearlyEqual(DelayOf(B, 0), 130.0, 0.5), TEXT("Drain: attacker's delay +30"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("isel") }, { TEXT("frost_golem") }, TEXT("isel"), 3, 0);
		const int32 Before = B.Units[0].HP;
		B.Execute(Use(TEXT("glacier"), 1));
		Check(!B.bTurnActive && B.Units[0].HP < Before && B.Units[1].HP == B.Units[1].MaxHP && B.Units[1].NextAt < 200.0,
			FString::Printf(TEXT("Repel: loses all, takes the hit (%d damage), enemy advances"), Before - B.Units[0].HP));
	}
	{
		FBattle B;
		Setup(B, { TEXT("brannoc") }, { TEXT("frost_golem") }, TEXT("brannoc"), 1, 0);
		B.Units[1].Statuses.Add(EStatus::SureDodge);
		B.Execute(Use(FString(), 1));
		Check(!B.bTurnActive && FMath::IsNearlyEqual(DelayOf(B, 0), 110.0, 0.5), TEXT("Dodge with only 1: the loss it can't pay adds +10 delay"));
		Setup(B, { TEXT("brannoc") }, { TEXT("frost_golem") }, TEXT("brannoc"), 3, 0);
		B.Units[1].Statuses.Add(EStatus::SureDodge);
		B.Execute(Use(FString(), 1));
		Check(B.Solid == 1 && B.Flicker == 0, TEXT("Dodge with 3: spends 1, loses 1 more"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren"), TEXT("isel") }, { TEXT("frost_golem") }, TEXT("wren"), 2, 1);
		FActionChoice Pass;
		Pass.Type = EActionType::Pass;
		B.Execute(Pass);
		Check(!B.bTurnActive && B.Units[1].bPassed && FMath::IsNearlyEqual(DelayOf(B, 0), 60.0, 0.5), TEXT("Pass: everything becomes 1 flickering for the next ally"));
		B.Units[2].NextAt = B.Units[0].NextAt = 500.0;
		B.Advance();
		Check(B.Current == 1 && B.Solid == 1 && B.Flicker == 1 && !B.Units[1].bPassed, TEXT("Pass: the ally starts with 1 solid + 1 flickering"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("kip") }, { TEXT("frost_golem") }, TEXT("frost_golem"), 2, 0);
		B.Units[0].Statuses.Add(EStatus::Defending);
		B.Execute(Use(TEXT("ice_breath"), 0));
		Check(B.Solid == 1 && B.Flicker == 0, TEXT("Defend: hitting a defender's weakness earns nothing"));
		Setup(B, { TEXT("kip") }, { TEXT("frost_golem") }, TEXT("frost_golem"), 2, 0);
		B.Execute(Use(TEXT("ice_breath"), 0));
		Check(B.Solid == 1 && B.Flicker == 1, TEXT("Enemies earn flickering Edge too"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("ash") }, { TEXT("bramble_wolf"), TEXT("spore_cap") }, TEXT("ash"), 3, 0);
		B.Execute(Use(TEXT("dusk_harvest"), INDEX_NONE));
		Check(B.Solid == 0 && !B.bTurnActive && B.Units[1].HP < B.Units[1].MaxHP, TEXT("Group attack: one block out of two targets still counts as Block"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("isel") }, { TEXT("frost_golem") }, TEXT("isel"), 2, 0);
		B.Units[1].Statuses.Add(EStatus::SureDodge);
		B.Units[0].Statuses.Add(EStatus::Poise);
		B.Execute(Use(TEXT("starfall"), INDEX_NONE));
		Check(B.Solid == 1 && B.Flicker == 0 && B.Units[1].HP < B.Units[1].MaxHP && B.Units[0].Has(EStatus::Poise), TEXT("Primordial: always lands, earns nothing, keeps Poise"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("maelle") }, { TEXT("frost_golem") }, TEXT("maelle"), 1, 0);
		B.Units[0].Statuses.Add(EStatus::Poise);
		B.Execute(Use(TEXT("chime"), 1));
		Check(B.Flicker == 1 && !B.Units[0].Has(EStatus::Poise), TEXT("Poise: the spell crits, earns a flickering one and spends Poise"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("isel") }, { TEXT("thornmother") }, TEXT("isel"), 1, 0);
		B.Execute(Use(TEXT("shatterstorm"), INDEX_NONE));
		Check(!B.bTurnActive && B.Units[1].Known.Contains(EDmg::Ice), TEXT("Burst: earns nothing, even on a weakness"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("kip") }, { TEXT("frost_golem") }, TEXT("kip"), 1, 0);
		Check(B.EdgeFor(0) == 2, TEXT("Head Start: Kip's first turn has 2"));
		B.Units[0].bHadTurn = true;
		Check(B.EdgeFor(0) == 1, TEXT("Head Start: later turns have 1"));
		B.Units[0].NextEdge = 9;
		Check(B.EdgeFor(0) == 3, TEXT("Party cap: 3 solid"));
		B.Execute(Use(TEXT("time_thief"), INDEX_NONE));
		Check(B.Flicker == 2 && B.Solid == 0, TEXT("Time Thief: gains 2 flickering"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("brannoc") }, { TEXT("frost_golem") }, TEXT("frost_golem"), 2, 0);
		B.Units[0].Statuses.Add(EStatus::Counter);
		for (int32 i = 0; i < 200 && B.Units[0].NextEdge == 0; ++i)
		{
			B.Units[0].HP = B.Units[0].MaxHP;
			B.Units[1].HP = B.Units[1].MaxHP;
			B.DoDamage(1, B.BasicAttack(1), { 0 });
		}
		Check(B.EdgeFor(0) == 2, TEXT("Riposte: after a block, Brannoc's next turn has 2"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren"), TEXT("kip") }, { TEXT("frost_golem") }, TEXT("wren"), 1, 1);
		B.Units[1].bReserve = true;
		FActionChoice Swap;
		Swap.Type = EActionType::Swap;
		Swap.SwapWith = 1;
		B.Execute(Swap);
		Check(B.Current == 1 && B.Solid == 1 && B.Flicker == 1 && B.bTurnActive, TEXT("Swap: free, the reserve member keeps the Edge left"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("isel") }, { TEXT("frost_golem") }, TEXT("isel"), 1, 0);
		B.Execute(Use(TEXT("glacier"), 1));
		Check(B.EdgeFor(1) == B.Units[1].Def->Edge + 1, TEXT("Punish: an elite that repels starts its next turn with +1 Edge"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("thornmother") }, TEXT("thornmother"), 3, 0);
		const FSkillDef Lash = *InDb.Skill(TEXT("lash"));
		const float Plain = B.RawDamage(1, 0, Lash, EDmg::Slash, 1.f);
		B.Units[1].Statuses.Add(EStatus::Empower);
		const float Expected = Plain * InDb.Tuning.EmpowerMult + InDb.Tuning.EmpowerMaxHP * B.Units[0].MaxHP;
		Check(FMath::IsNearlyEqual(B.RawDamage(1, 0, Lash, EDmg::Slash, 1.f), Expected, 0.1f), TEXT("Empower: next attack does the extra damage"));
		B.Units[0].HP = B.Units[0].MaxHP = 99999;
		B.Execute(Use(TEXT("lash"), 0));
		Check(!B.Units[1].Has(EStatus::Empower), TEXT("Empower: spent after one attack"));
		B.Units[1].Statuses.Add(EStatus::Empower);
		B.RemoveGuard(1, 99);
		Check(!B.Units[1].Has(EStatus::Empower) && B.Units[1].bBroken, TEXT("Break: strips Empower"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("frost_golem") }, TEXT("wren"), 1, 0);
		FActionChoice Defend;
		Defend.Type = EActionType::Defend;
		B.Execute(Defend);
		Check(B.Units[0].NextFlicker == 0, TEXT("Defend: no extra Edge if nobody attacks"));
		for (int32 i = 0; i < 3; ++i)
		{
			B.Units[0].HP = B.Units[0].MaxHP;
			B.DoDamage(1, B.BasicAttack(1), { 0 });
		}
		B.Units[1].NextAt = 9999.0;
		B.Advance();
		Check(B.Solid == 1 && B.Flicker == 1, TEXT("Defend: attacked 3 times, next turn has 1 solid + 1 flickering (only once)"));
		B.Units[0].Statuses.Remove(EStatus::Defending);
		B.Units[0].HP = B.Units[0].MaxHP;
		B.DoDamage(1, B.BasicAttack(1), { 0 });
		Check(B.Units[0].NextFlicker == 0, TEXT("Defend: attacked without defending gives nothing"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren"), TEXT("kip"), TEXT("isel") }, { TEXT("frost_golem") }, TEXT("wren"), 1, 0);
		B.Execute(Use(TEXT("rally"), 0));
		B.Execute(Use(TEXT("rally"), 0));
		Check(B.Units[1].NextFlicker == 2 && B.Units[2].NextFlicker == 2 && B.Units[0].NextFlicker == 0, TEXT("Rally: every other ally gets 2 flickering Edge, and it does not add up"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("brannoc") }, { TEXT("spore_cap") }, TEXT("brannoc"), 1, 0);
		const float Plain = B.RawDamage(0, 1, *InDb.Skill(TEXT("crushing_blow")), EDmg::Blunt, 1.f);
		B.Units[1].Statuses.Add(EStatus::Brittle);
		B.Units[1].HP = B.Units[1].MaxHP = 1000000;
		const float Brittle = B.RawDamage(0, 1, *InDb.Skill(TEXT("crushing_blow")), EDmg::Blunt, 2.7f);
		int32 Before = B.Units[1].HP;
		B.Units[0].Statuses.Add(EStatus::SureDodge);
		for (int32 i = 0; i < 40 && B.Units[1].HP == Before; ++i) { B.DoDamage(0, *InDb.Skill(TEXT("crushing_blow")), { 1 }); }
		const float Affinity = B.Units[1].AffinityOf(EDmg::Blunt) > 1.01f ? InDb.Tuning.WeakMult : B.Units[1].AffinityOf(EDmg::Blunt);
		Check(Plain > 0.f && (Before - B.Units[1].HP) > 0.94f * Brittle * Affinity * InDb.Tuning.CritMult, TEXT("Crushing Blow: always crits a Brittle target"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("isel") }, { TEXT("spore_cap") }, TEXT("isel"), 1, 0);
		B.Units[1].HP = B.Units[1].MaxHP = 1000000;
		B.DoDamage(0, *InDb.Skill(TEXT("comet")), { 1 });
		const int32 Once = 1000000 - B.Units[1].HP;
		B.Execute(Use(TEXT("overcharge"), 0));
		const int32 Before = B.Units[1].HP;
		B.DoDamage(0, *InDb.Skill(TEXT("comet")), { 1 });
		const float Ratio = static_cast<float>(Before - B.Units[1].HP) / FMath::Max(1, Once);
		Check(Ratio > 5.3f && Ratio < 6.7f && !B.Units[0].Has(EStatus::Overcharge), FString::Printf(TEXT("Overcharge: the next spell gets +5 hits, once (x%.1f damage)"), Ratio));
	}
	{
		// Every move takes the same time.
		bool bSame = true;
		for (const TCHAR* Id : { TEXT("warm_glow"), TEXT("ember_strike"), TEXT("wildfire") })
		{
			FBattle B;
			Setup(B, { TEXT("wren") }, { TEXT("frost_golem") }, TEXT("wren"), 1, 0);
			B.Units[1].Statuses.Add(EStatus::Defending);   // no bonus Edge
			B.Execute(Use(Id, FCString::Strcmp(Id, TEXT("warm_glow")) == 0 ? 0 : 1));
			bSame &= !B.bTurnActive && FMath::IsNearlyEqual(DelayOf(B, 0), 100.0, 0.5);
		}
		Check(bSame, TEXT("Same delay: a heal, a Normal hit and an Ultra all take 100"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("kip") }, { TEXT("thornmother"), TEXT("bramble_wolf") }, TEXT("kip"), 1, 0);
		auto Moved = [&B](int32 i) { return (B.Units[i].NextAt - 200.0) * B.SpeedOf(B.Units[i]) / 100.0; };
		for (int32 i = 0; i < 4; ++i) { B.PushBack(1, 30.f); B.PushBack(2, 30.f); }
		Check(FMath::IsNearlyEqual(Moved(1), 40.0, 0.1) && FMath::IsNearlyEqual(Moved(2), 60.0, 0.1), TEXT("Pushback limit: 4 Pins move a boss 40 and others 60"));
		B.bTurnActive = false;
		B.Units[0].NextAt = 9999.0;
		B.Units[2].NextAt = 9999.0;
		B.Advance();
		Check(B.Units[1].Pushed == 0.f, TEXT("Pushback limit: starts again after its turn"));
	}
	{
		FBattle B;
		FEncounterDef Fight;
		Fight.Party = { TEXT("brannoc") };
		Fight.Enemies = { TEXT("bramble_wolf"), TEXT("thornmother") };
		auto Factors = [&](int32 Offset) { B.Start(InDb, Fight, 7, 45, Offset); return FVector4f(B.LevelFactor(B.Units[0], B.Units[1]), B.LevelFactor(B.Units[1], B.Units[0]), B.LevelFactor(B.Units[0], B.Units[2]), B.LevelFactor(B.Units[2], B.Units[0])); };
		Check(Factors(0).Equals(FVector4f(1.f, 1.f, 1.f, 1.f), 0.001f), TEXT("Level difference: none at the same level"));
		// Written with levelStep, so the checks stay true when it is tuned. Order: hit wolf, hit by wolf, hit boss, hit by boss.
		const float S = InDb.Tuning.LevelStep;
		const float Top = InDb.Tuning.LevelMax;
		Check(Factors(5).Equals(FVector4f(1.f + 5 * S, 1.f, 1.f + 5 * S, 1.f), 0.001f), TEXT("Level difference: 5 above = enemies take more, and still hit at 100%"));
		Check(Factors(-5).Equals(FVector4f(1.f, 1.f + 5 * S, 1.f, 1.f + 5 * S), 0.001f), TEXT("Level difference: 5 below = the party takes more, and still hits at 100%"));
		Check(Factors(20).Equals(FVector4f(FMath::Min(Top, 1.f + 20 * S), 1.f, 1.f + 10 * S, 1.f), 0.001f), TEXT("Level difference: 20 above counts as 10 against a boss"));
		Check(Factors(-20).Equals(FVector4f(1.f, FMath::Min(Top, 1.f + 20 * S), 1.f, FMath::Min(Top, 1.f + 20 * S)), 0.001f), TEXT("Level difference: 20 below counts in full, boss or not"));
		FCombatant High = B.Units[0], Low = B.Units[1];
		High.Level = 99;
		Low.Level = 1;
		Check(FMath::IsNearlyEqual(B.LevelFactor(High, Low), FMath::Min(Top, 1.f + 98 * S), 0.001f) && B.LevelFactor(Low, High) == 1.f, TEXT("Level difference: never below 100% or above the cap"));
	}
	{
		// Stats at level 1 and 99, and the cap of 200.
		const FUnitDef* Isel = InDb.Units.Find(TEXT("isel"));
		const FUnitDef* Wren = InDb.Units.Find(TEXT("wren"));
		const FUnitDef Low = InDb.AtLevel(*Isel, 1), High = InDb.AtLevel(*Isel, 99);
		Check(Low.MAG == FMath::RoundToInt(Isel->Growth[TEXT("mag")].X) && High.MAG == 200 && High.AGI == 158, FString::Printf(TEXT("Growth: Isel's Magic %d at Lv 1, 188 + 12 from Heartflames at Lv 99 (got %d)"), Low.MAG, High.MAG));
		bool bCapped = true, bSlots = true;
		for (const TPair<FString, FUnitDef>& Pair : InDb.Units)
		{
			for (int32 Level = 1; Level <= 99; ++Level)
			{
				const FUnitDef Def = InDb.AtLevel(Pair.Value, Level);
				bCapped &= FMath::Max(FMath::Max3(Def.STR, Def.DEX, Def.MAG), FMath::Max3(Def.END, Def.AGI, Def.LCK)) <= 200;
				bSlots &= Def.bEnemy || Def.Skills.Num() + Def.PassiveSkills.Num() + Def.Passives.Num() <= 8;
				for (const FString& Id : Def.Skills) { bSlots &= Def.bEnemy || InDb.Skill(Id)->Unlock <= Level; }
			}
		}
		Check(bCapped, TEXT("Stats never go above 200 at any level"));
		Check(bSlots, TEXT("At most 8 skills with passives, and only learned ones, at every level"));
		const FUnitDef W1 = InDb.AtLevel(*Wren, 1), W45 = InDb.AtLevel(*Wren, 45);
		int32 Fixed = 0, Flames = 0;
		for (const TPair<FString, FVector2f>& Pair : Wren->Growth) { Fixed += FMath::RoundToInt(FMath::Lerp(Pair.Value.X, Pair.Value.Y, 44.f / 98.f)); }
		for (const FFlameStats& Flame : Wren->Flames) { for (int32 At : Flame.Levels) { Flames += At <= 45 ? Flame.Stats.Num() : 0; } }
		const int32 Sum = W45.STR + W45.DEX + W45.MAG + W45.END + W45.AGI + W45.LCK;
		Check(W1.MAG == FMath::RoundToInt(Wren->Growth[TEXT("mag")].X) && Sum - Fixed - Flames == 5 * 44, FString::Printf(TEXT("Wren: 5 stat points per level (%d at Lv 45)"), Sum - Fixed - Flames));
		Check(InDb.Skill(TEXT("wildfire"))->Tier() == ETier::Ultra && InDb.Skill(TEXT("glacier"))->Tier() == ETier::Heavy && InDb.Skill(TEXT("ember_strike"))->Tier() == ETier::Normal && InDb.Skill(TEXT("pin"))->Tier() == ETier::Small,
			TEXT("Tiers: Wildfire Ultra, Glacier Heavy, Ember Strike Normal, Pin Small"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("frost_golem") }, TEXT("wren"), 1, 0);
		bool bMax = true;
		for (int32 Count : B.ItemCounts) { bMax &= Count <= 10; }
		Check(bMax, TEXT("Items: at most 10 of each per battle"));
		B.OwnDefs[0]->Mods = { TEXT("p_type:Fire"), TEXT("p_low:0.5"), TEXT("p_execute:0.5") };
		B.Units[0].HP = B.Units[1].HP = 1;
		Check(FMath::IsNearlyEqual(B.PassiveDamage(B.Units[0], B.Units[1], EDmg::Fire), InDb.Tuning.PassiveCap, 0.001f), TEXT("Passives: extra damage stops at the cap"));
		B.Units[1].Statuses.Add(EStatus::Bravery);
		B.Units[1].HP = B.Units[1].MaxHP;
		B.Execute(Use(TEXT("sunpiercer"), 1));
		Check(!B.Units[1].Has(EStatus::Bravery), TEXT("Sunpiercer: removes Bravery"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("maelle") }, { TEXT("thornmother") }, TEXT("maelle"), 1, 0);
		FStatusApply Quiet;
		Quiet.Status = EStatus::Silence;
		B.TryApplyStatus(0, 1, Quiet);
		Check(B.Units[1].Has(EStatus::Silence) && B.Units[1].Statuses[EStatus::Silence].Turns == 1, TEXT("Boss: Silence lasts 1 turn"));
	}
	{
		// The main character ends at least 150 total stat points above everyone else.
		auto Sum = [&InDb](const FString& Id, int32 Level) { const FUnitDef D = InDb.AtLevel(*InDb.Units.Find(Id), Level); return D.STR + D.DEX + D.MAG + D.END + D.AGI + D.LCK; };
		int32 Best = 0;
		bool bAhead = true;
		for (const TCHAR* Id : { TEXT("brannoc"), TEXT("isel"), TEXT("kip"), TEXT("maelle"), TEXT("ash") })
		{
			Best = FMath::Max(Best, Sum(Id, 99));
			for (int32 Level = 2; Level <= 99; ++Level) { bAhead &= Sum(TEXT("wren"), Level) >= Sum(Id, Level); }
		}
		Check(Sum(TEXT("wren"), 99) >= Best + 150 && bAhead, FString::Printf(TEXT("Wren: 150+ more total stats at Lv 99 (%d, best other %d), and never behind"), Sum(TEXT("wren"), 99), Best));
	}

	{
		FCombatDatabase Combos = InDb;
		Combos.Tuning.bAICombos = true;
		bool bOnce = true;
		for (const TPair<FString, FUnitDef>& Pair : Combos.Units)
		{
			for (int32 Level = 1; !Pair.Value.bEnemy && Level <= 99; ++Level)
			{
				const FUnitDef Def = Combos.AtLevel(Pair.Value, Level);
				TSet<FString> Seen(Def.Skills);
				Seen.Append(Def.PassiveSkills);
				bOnce &= Seen.Num() == Def.Skills.Num() + Def.PassiveSkills.Num();
			}
		}
		Check(bOnce, TEXT("No skill fills two slots, at any level"));
	}

	{
		// Shaking: every popup says how hard its unit shakes.
		FBattle B;
		Setup(B, { TEXT("wren"), TEXT("brannoc"), TEXT("isel"), TEXT("maelle") }, { TEXT("frost_golem") }, TEXT("wren"), 9, 0);
		auto ShakeOf = [&B](int32 Target, int32 Amount, const TCHAR* Prefix, bool bHit)
		{
			B.Popups.Reset();
			B.Damage(Target, Amount, FLinearColor::White, Prefix, bHit);
			FPopup Out = B.Popups[0];
			for (const FPopup& Popup : B.Popups) { Out.Shake = FMath::Max(Out.Shake, Popup.Shake); Out.bShakeScreen |= Popup.bShakeScreen; }
			return Out;
		};
		const FPopup Tick = ShakeOf(0, 1, TEXT("Poison "), false), Plain = ShakeOf(0, 1, TEXT(""), true), Weak = ShakeOf(0, 1, TEXT("WEAK "), true), Crit = ShakeOf(0, 1, TEXT("WEAK CRIT "), true);
		const FPopup Huge = ShakeOf(1, FMath::CeilToInt(0.4f * B.Units[1].MaxHP), TEXT(""), true), Down = ShakeOf(0, 99999, TEXT(""), true);
		Check(0.f < Tick.Shake && Tick.Shake < Plain.Shake && Plain.Shake < Weak.Shake && Weak.Shake < Crit.Shake && Crit.Shake <= 1.f && Down.Shake == 1.f, TEXT("Shaking: Poison < hit < weak hit < crit < KO"));
		Check(!Plain.bShakeScreen && !Crit.bShakeScreen && Huge.bShakeScreen && Down.bShakeScreen, TEXT("Shaking: only huge hits and KOs shake the whole screen"));
		B.Popups.Reset();
		B.RemoveGuard(4, 99);
		Check(B.Popups.ContainsByPredicate([](const FPopup& Popup) { return Popup.bShakeScreen && Popup.Shake == 1.f; }), TEXT("Shaking: a Break shakes the whole screen"));
	}

	// ---- The Unique Heartflames
	const TArray<FString> Four = { TEXT("wren"), TEXT("brannoc"), TEXT("isel"), TEXT("maelle") };
	auto AllHave = [](FBattle& B, EStatus Status) { bool bAll = true; for (const FCombatant& U : B.Units) { bAll &= U.bEnemy || U.Has(Status); } return bAll; };
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("frost_golem") }, TEXT("wren"), 9, 0);
		B.Units[0].Kindle = 2;
		B.Units[1].MaxHP = B.Units[1].HP = 1000000;
		const FSkillDef& Lanterns = *InDb.Skill(TEXT("hundred_lanterns"));
		const FSkillDef& Flash = *InDb.Skill(TEXT("flashover"));
		Check(FMath::IsNearlyEqual(B.PowerOf(0, Lanterns), 3.1f, 0.001f) && FMath::IsNearlyEqual(B.PowerOf(0, Flash), 2.f, 0.001f), TEXT("Hundred Lanterns +0.5 and Flashover +0.4 Power per Kindle"));
		B.Execute(Use(TEXT("flashover"), 1));
		Check(B.Units[0].Kindle == 2, TEXT("Flashover: keeps the Kindle"));
		B.Execute(Use(TEXT("hundred_lanterns"), 1));
		Check(B.Units[0].Kindle == 0 && !B.CanUseSkill(0, Lanterns), TEXT("Hundred Lanterns: spends the Kindle, once per battle"));
		B.OwnDefs[0]->Mods = { TEXT("p_twice"), TEXT("p_kindle:4") };
		const bool bAgain = B.CanUseSkill(0, Lanterns);
		B.Execute(Use(TEXT("hundred_lanterns"), 1));
		Check(bAgain && !B.CanUseSkill(0, Lanterns), TEXT("Second Dawn: twice, not three times"));
		for (int32 i = 0; i < 6; ++i) { B.TickStartOfTurn(0); }
		Check(B.Units[0].Kindle == 4, TEXT("Eternal Wick: Kindle holds 4"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("frost_golem") }, TEXT("wren"), 3, 0);
		FActionChoice Attune;
		Attune.Type = EActionType::Attune;
		Attune.Attune = 1;
		B.Execute(Attune);
		Check(B.Solid == 2 && B.Units[0].AffinityOf(EDmg::Ice) > 1.f && B.Units[0].AffinityOf(EDmg::Dark) == 1.f, TEXT("Attune: 1 Edge, swaps all of Wren's affinities"));
		B.OwnDefs[0]->Mods = { TEXT("p_freeattune") };
		B.Units[0].bFreeAttuneUsed = false;
		Attune.Attune = 0;
		B.Execute(Attune);
		const int32 After = B.Solid;
		Attune.Attune = 1;
		B.Execute(Attune);
		Check(After == 2 && B.Solid == 1, TEXT("Open Heart: only the first Attune is free"));
		FBattle Low;
		FEncounterDef Fight;
		Fight.Party = { TEXT("wren") };
		Fight.Enemies = { TEXT("frost_golem") };
		Low.Start(InDb, Fight, 7, 13);
		Check(Low.AttuneOptions(0).Num() == 0 && B.AttuneOptions(1).Num() == 0, TEXT("Attune: not before Lv 14, and only for Wren"));
	}
	{
		FBattle B;
		Setup(B, Four, { TEXT("frost_golem") }, TEXT("brannoc"), 9, 0);
		B.Execute(Use(TEXT("shelter_of_light"), 0));
		const bool bShelter = AllHave(B, EStatus::Veil) && AllHave(B, EStatus::Shell);
		B.Execute(Use(TEXT("rampart"), 0));
		const bool bRampart = AllHave(B, EStatus::Protect) && AllHave(B, EStatus::Ward);
		B.Execute(Use(TEXT("choir"), 0));
		Check(bShelter && bRampart && AllHave(B, EStatus::Haste), TEXT("Shelter of Light, Rampart and Choir: their buffs reach all allies"));
	}
	{
		FBattle B;
		Setup(B, Four, { TEXT("frost_golem") }, TEXT("brannoc"), 9, 0);
		B.Execute(Use(TEXT("oath_of_stone"), 0));
		FSkillDef Hits;
		Hits.Id = TEXT("test");
		Hits.Type = EDmg::Wind;
		Hits.Target = ETarget::Enemy;
		Hits.Power = 0.1f;
		Hits.Hits = 3;
		FSkillDef Primal = Hits;
		Primal.Type = EDmg::Primordial;
		B.Current = 4;
		const EEdgeResult Through = B.ExecuteSkill(4, Primal, 1, false);
		Check(Through != EEdgeResult::Block && B.Units[1].StacksOf(EStatus::Oath) == 2, TEXT("Oath of Stone: Primordial goes through and doesn't use it up"));
		const EEdgeResult First = B.ExecuteSkill(4, Hits, 1, false);
		const int32 Left = B.Units[0].StacksOf(EStatus::Oath);
		const EEdgeResult Second = B.ExecuteSkill(4, Hits, 0, false);
		const EEdgeResult Third = B.ExecuteSkill(4, Hits, 0, false);
		Check(First == EEdgeResult::Block && Second == EEdgeResult::Block && Third != EEdgeResult::Block && Left == 1, TEXT("Oath of Stone: blocks 2 whole attacks on anyone, spells too"));
		Check(B.Units[1].Blocks == 1, TEXT("Blocks are counted for Retribution, once per attack"));
		const FSkillDef& Payback = *InDb.Skill(TEXT("retribution"));
		B.Units[1].Blocks = 2;
		const float Two = B.PowerOf(1, Payback);
		B.Units[1].Blocks = 20;
		Check(FMath::IsNearlyEqual(Two, 2.2f, 0.001f) && FMath::IsNearlyEqual(B.PowerOf(1, Payback), 4.f, 0.001f), TEXT("Retribution: +0.3 per block, up to +2.4"));
		B.OwnDefs[1]->Mods = { TEXT("p_stand"), TEXT("p_block:1") };
		Hits.Type = EDmg::Blunt;
		bool bBlocked = true;
		B.Units[1].Statuses.Reset();
		for (int32 i = 0; i < 10; ++i) { B.Units[1].HP = B.Units[1].MaxHP; const EEdgeResult Got = B.ExecuteSkill(4, Hits, 1, false); bBlocked &= Got == EEdgeResult::Block || Got == EEdgeResult::Miss; }
		Check(bBlocked && InDb.Skill(TEXT("tower_shield"))->Specials.Contains(TEXT("p_block:0.1")), TEXT("Tower Shield: adds to the block chance"));
		B.Damage(1, 99999, FLinearColor::White, TEXT(""));
		const int32 Stood = B.Units[1].HP;
		B.Damage(1, 99999, FLinearColor::White, TEXT(""));
		Check(Stood == 1 && !B.Units[1].Alive(), TEXT("Standing Ground: survives one KO at 1 HP, not two"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("isel"), TEXT("ash") }, { TEXT("thornmother") }, TEXT("isel"), 9, 0);
		B.Units[2].MaxHP = B.Units[2].HP = 1000000;
		B.Execute(Use(TEXT("unravel"), 2));
		FCombatant& Boss = B.Units[2];
		Check(Boss.AffinityOf(EDmg::Slash) == 1.f && Boss.AffinityOf(EDmg::Dark) == 1.f && Boss.AffinityOf(EDmg::Electric) == 1.f && Boss.AffinityOf(EDmg::Pierce) < 1.f && Boss.Known.Num() == Combat::NumAffinityTypes,
			TEXT("Unravel: Block, Drain and Repel become Normal, Resist stays, all is revealed"));
		B.EndTurn(2, 100); B.EndTurn(2, 100);
		const bool bStill = Boss.Has(EStatus::Unraveled);
		B.EndTurn(2, 100);
		Check(bStill && Boss.AffinityOf(EDmg::Slash) < -1.5f, TEXT("Unravel: lasts 3 of the target's turns"));
		Check(B.TypeOf(0, 2, *InDb.Skill(TEXT("prism_beam"))) == EDmg::Ice, TEXT("Prism Beam: picks Ice against the Thornmother"));
		const int32 Guard = Boss.Guard;
		B.ExecuteSkill(0, *InDb.Skill(TEXT("singularity")), 2, false);
		Check(Boss.Guard == Guard - 1, TEXT("Singularity: removes 1 Guard shield"));
		FSkillDef Spell;
		Spell.Type = EDmg::Wind;
		Spell.Power = 0.1f;
		Spell.Hits = 3;
		auto CountHits = [&B, &Spell]() { B.Log.Reset(); B.ExecuteSkill(0, Spell, 2, false); int32 Seen = 0; for (const FString& Line : B.Log) { Seen += Line.Contains(TEXT(" takes ")) ? 1 : 0; } return Seen; };
		B.OwnDefs[0]->Mods.Reset();
		const int32 Plain = CountHits();
		B.OwnDefs[0]->Mods = { TEXT("p_multihit:1") };
		const int32 More = CountHits();
		Spell.Hits = 1;
		Check(Plain == 3 && More == 4 && CountHits() == 1, TEXT("Fracture: +1 hit, only for multi-hit spells"));
	}
	{
		// Passives that work at the start of a battle.
		FCombatDatabase Db2 = InDb;
		Db2.Units[TEXT("isel")].Prefer = { TEXT("cold_reading") };
		Db2.Units[TEXT("maelle")].Prefer = { TEXT("calm_heart") };
		Db2.Units[TEXT("isel")].PreferCombo.Reset();
		Db2.Units[TEXT("maelle")].PreferCombo.Reset();
		FEncounterDef Fight;
		Fight.Party = { TEXT("isel"), TEXT("maelle") };
		Fight.Enemies = { TEXT("frost_golem"), TEXT("pale_flame") };
		FBattle B, Before;
		B.Start(Db2, Fight, 7, 90);
		Before.Start(Db2, Fight, 7, 50);
		Check(B.Units[2].Known.Num() == 1 && B.Units[3].Known.Num() == 1 && Before.Units[2].Known.Num() == 0, TEXT("Cold Reading: one affinity of every enemy known at the start"));
		Check(B.Units[1].Focus == 2 && B.Units[0].Focus == 0, TEXT("Calm Heart: starts with 2 Focus"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("kip"), TEXT("ash") }, { TEXT("frost_golem") }, TEXT("kip"), 3, 0);
		B.Units[1].NextAt = 190.0;
		B.Units[2].NextAt = 120.0;
		const float Slow = B.SpeedOf(B.Units[0]);
		B.OwnDefs[0]->Mods = { TEXT("p_speed:0.15"), TEXT("p_freeitem") };
		Check(FMath::IsNearlyEqual(B.SpeedOf(B.Units[0]), 1.15f * Slow, 0.01f), TEXT("Quicksilver: Speed +15%"));
		FActionChoice Item;
		Item.Type = EActionType::Item;
		Item.Item = 0;
		Item.Target = 0;
		B.Execute(Item);
		const int32 After = B.Solid;
		B.Execute(Item);
		Check(After == 3 && B.Solid == 2, TEXT("Sleight of Hand: only the first item is free"));
		const double Was = B.Units[2].NextAt;
		B.Execute(Use(TEXT("rewind"), 2));
		Check(FMath::IsNearlyEqual((B.Units[2].NextAt - Was) * B.SpeedOf(B.Units[2]) / 100.0, 40.0, 0.5), TEXT("Rewind: pushes the target back 40"));
		B.Execute(Use(TEXT("borrowed_time"), 1));
		B.bAutoParty = false;
		B.Advance();
		const bool bNext = B.Current == 1;
		B.FinishTurn();
		Check(bNext && B.TargetsFor(0, ETarget::OtherAlly).Num() == 1 && !B.CanUseSkill(0, *InDb.Skill(TEXT("borrowed_time"))), TEXT("Borrowed Time: that ally acts next, never Kip himself, once per battle"));
		Check(FMath::IsNearlyEqual(DelayOf(B, 1), 50.0, 1.0) && B.Units[1].LateDelay == 0, TEXT("Borrowed Time: 50 longer wait after that turn, only once"));
	}
	{
		FBattle B;
		Setup(B, Four, { TEXT("frost_golem") }, TEXT("maelle"), 9, 0);
		B.OwnDefs[3]->Mods = { TEXT("p_regen:0.08") };
		FStatusApply Regen;
		Regen.Status = EStatus::Regen;
		B.TryApplyStatus(3, 0, Regen);
		B.Units[0].HP = 1;
		B.TickStartOfTurn(0);
		Check(B.Units[0].HP == 1 + FMath::RoundToInt(0.08f * B.Units[0].MaxHP), TEXT("Resonance: Regen heals 8%"));
		B.Execute(Use(TEXT("vigil"), 0));
		B.Damage(2, 99999, FLinearColor::White, TEXT(""));
		const bool bUp = B.Units[2].HP == FMath::RoundToInt(0.4f * B.Units[2].MaxHP);
		B.Damage(1, 99999, FLinearColor::White, TEXT(""));
		Check(bUp && !B.Units[1].Alive(), TEXT("Vigil: the first ally to fall gets up with 40% HP, the second doesn't"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("ash") }, { TEXT("frost_golem") }, TEXT("ash"), 9, 0);
		B.OwnDefs[0]->Mods = { TEXT("p_freehp") };
		B.Units[1].MaxHP = B.Units[1].HP = 1000000;
		B.Execute(Use(TEXT("oblivion"), 1));
		const bool bFree = B.Units[0].HP == B.Units[0].MaxHP;
		B.Execute(Use(TEXT("oblivion"), 1));
		Check(bFree && B.Units[0].HP == B.Units[0].MaxHP - FMath::RoundToInt(0.26f * B.Units[0].MaxHP), TEXT("Free Offering: only the first skill costs no HP"));
		const float Half = B.PactBonus(B.Units[0], B.Units[0].MaxHP / 2), Plain = B.PactBonus(B.Units[0], 1);
		B.OwnDefs[0]->Mods = { TEXT("p_pact:0.8") };
		Check(FMath::IsNearlyEqual(Half, 0.25f, 0.01f) && FMath::IsNearlyEqual(Plain, 0.4f, 0.001f) && FMath::IsNearlyEqual(B.PactBonus(B.Units[0], 1), 0.8f, 0.01f), TEXT("Pact: up to +40%, with Deep Pact up to +80%"));
		B.Execute(Use(TEXT("nothing_left"), 1));
		Check(B.Units[0].HP == 1 && B.Units[1].HP < B.Units[1].MaxHP && !B.CanUseSkill(0, *InDb.Skill(TEXT("nothing_left"))), TEXT("Nothing Left: pays all HP but 1, once per battle"));
		B.Units[1].HP = 1;
		B.Units[0].Statuses.Reset();
		B.Execute(Use(TEXT("soul_reap"), 1));
		Check(B.Units[0].Has(EStatus::Poise), TEXT("Soul Reap: a kill grants Poise"));
		FBattle R;
		Setup(R, { TEXT("ash") }, { TEXT("frost_golem") }, TEXT("ash"), 9, 0);
		R.OwnDefs[1]->Affinity.Add(EDmg::Dark, -2.f);
		R.Execute(Use(TEXT("nothing_left"), 1));
		Check(!R.Units[0].Alive(), TEXT("Nothing Left: if it is repelled, Ash falls"));
	}
	{
		bool bUltra = true;
		for (const TCHAR* Id : { TEXT("hundred_lanterns"), TEXT("singularity"), TEXT("thousand_cuts"), TEXT("knell"), TEXT("nothing_left"), TEXT("oblivion") }) { bUltra &= InDb.Skill(Id)->Tier() == ETier::Ultra; }
		int32 Count = 0, Early = 0;
		for (const TPair<FString, FSkillDef>& Pair : InDb.Skills)
		{
			Count += Pair.Value.Flame.StartsWith(TEXT("U-")) ? 1 : 0;
			Early += Pair.Value.Flame.StartsWith(TEXT("U-")) && Pair.Value.Unlock < 61 ? 1 : 0;
		}
		Check(bUltra && Count == 36 && Early == 0, FString::Printf(TEXT("36 Unique skills, none before Lv 61, the big ones are Ultra (got %d)"), Count));
	}
	// ---- Story bosses and the guest
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("oilmaw") }, TEXT("wren"), 9, 0);
		const int32 Edge = B.EdgeFor(1);
		const bool bBefore = B.Units[1].AffinityOf(EDmg::Fire) > 1.f && B.Units[1].Phase == INDEX_NONE;
		B.Units[1].Known.Add(EDmg::Fire);
		B.Damage(1, FMath::CeilToInt(0.55f * B.Units[1].MaxHP), FLinearColor::White, TEXT(""));
		Check(bBefore && B.Units[1].Phase == 0 && B.Units[1].AffinityOf(EDmg::Fire) < 0.f && B.Units[1].AffinityOf(EDmg::Slash) > 1.f, TEXT("Oilmaw below 50%: Fire turns from weakness to drain"));
		Check(!B.Units[1].Known.Contains(EDmg::Fire), TEXT("New phase: an affinity that changed has to be found again"));
		Check(B.EdgeFor(1) == Edge + 1 && B.Units[1].Skills().Contains(TEXT("om_flare")) && !B.Units[1].Def->Skills.Contains(TEXT("om_flare")), TEXT("New phase: +1 Edge and new skills"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("lumen") }, TEXT("wren"), 9, 0);
		B.Damage(1, FMath::CeilToInt(0.8f * B.Units[1].MaxHP), FLinearColor::White, TEXT(""));
		Check(B.Units[1].Phase == 1 && B.Units[1].AffinityOf(EDmg::Light) > 1.f, TEXT("One huge hit can skip a phase"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("warden") }, TEXT("wren"), 1, 0);
		FCombatant& Warden = B.Units[1];
		Warden.Known.Add(EDmg::Electric);
		const bool bMirror = Warden.AffinityOf(EDmg::Slash) < -1.f && Warden.AffinityOf(EDmg::Electric) > 1.f;
		Warden.bHadTurn = true;
		Warden.NextAt = 101.0;
		B.bTurnActive = false;
		B.Advance();
		Check(bMirror && Warden.Stance == 1 && Warden.AffinityOf(EDmg::Ice) < -1.f && Warden.AffinityOf(EDmg::Blunt) > 1.f, TEXT("Warden Seven: Mirror becomes Prism at the start of its turn"));
		const bool bForgot = !Warden.Known.Contains(EDmg::Electric);
		B.SetShape(1, Warden.Phase, 0);
		Check(bForgot && Warden.Known.Contains(EDmg::Electric), TEXT("Warden Seven: what you learned about a shape comes back with it"));
	}
	{
		FEncounterDef Fight;
		Fight.Party = { TEXT("wren") };
		Fight.Guests = { TEXT("grey") };
		Fight.Enemies = { TEXT("frost_golem") };
		FBattle B;
		B.Start(InDb, Fight, 7, 45);
		const int32 Grey = Unit(B, TEXT("grey")), Golem = Unit(B, TEXT("frost_golem"));
		B.Units[Golem].MaxHP = B.Units[Golem].HP = 1000000;
		const TArray<int32> Items = B.ItemCounts;
		for (FCombatant& U : B.Units) { U.NextAt = 500.0; }
		B.Units[Grey].NextAt = 1.0;
		B.Advance();
		Check(B.Current == Grey && !B.bAwaitingInput && B.ItemCounts == Items, TEXT("Guest: Grey acts alone and uses none of your items"));
		const FSkillDef& Day = *InDb.Skill(TEXT("daybreak"));
		B.Units[Grey].LastBlood = EDmg::None;
		const float Plain = B.PowerOf(Grey, Day);
		B.Units[Grey].LastBlood = EDmg::Light;
		const float Same = B.PowerOf(Grey, Day);
		B.Units[Grey].LastBlood = EDmg::Dark;
		Check(FMath::IsNearlyEqual(B.PowerOf(Grey, Day), 1.4f * Plain, 0.01f) && FMath::IsNearlyEqual(Same, Plain, 0.001f), TEXT("Twin Blood: +40% Power only when Light follows Dark (or the reverse)"));
		B.Damage(0, 99999, FLinearColor::White, TEXT(""));
		Check(B.Units[Grey].Alive() && B.CheckEnd() && B.Result == EBattleResult::Defeat, TEXT("Guest: the fight is lost when your own party falls"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren"), TEXT("isel") }, { TEXT("halden") }, TEXT("wren"), 9, 0);
		const int32 Halden = 2;
		B.Units[Halden].MaxHP = B.Units[Halden].HP = 1000000;
		const FSkillDef& Move = *InDb.Skill(TEXT("ember_strike"));
		const bool bFresh = !B.IsRead(0, Halden, Move, EDmg::Fire);
		B.Execute(Use(TEXT("ember_strike"), Halden));
		const int32 HP = B.Units[Halden].HP;
		B.Solid = 9;
		B.Execute(Use(TEXT("ember_strike"), Halden));
		Check(bFresh && B.Units[Halden].HP == HP && B.Solid == 6, TEXT("Halden: blocks a move he has just seen (spends 1, loses 2 more)"));
		Check(!B.IsRead(0, Halden, Move, EDmg::Primordial), TEXT("Halden: can't read Primordial"));
		B.Units[Halden].bBroken = true;
		const bool bOpen = !B.IsRead(0, Halden, Move, EDmg::Fire);
		B.Units[Halden].bBroken = false;
		const int32 Limit = B.Units[Halden].ReadMoves();
		for (const TCHAR* Id : { TEXT("glacier"), TEXT("gale"), TEXT("dark_bolt"), TEXT("shadow_cut"), TEXT("smite"), TEXT("") })
		{
			if (*Id && !InDb.Skill(Id)) { continue; }
			B.Solid = 9; B.bTurnActive = true; B.Units[0].SP = 999; B.Units[0].HP = B.Units[0].MaxHP;
			B.Execute(Use(Id, Halden));
		}
		Check(bOpen && B.Units[Halden].Read.Num() <= Limit, FString::Printf(TEXT("Halden: reads nothing while Broken, and remembers at most %d moves"), Limit));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("seraph"), TEXT("storm_bell"), TEXT("storm_bell") }, TEXT("seraph"), 9, 0);
		const FSkillDef& Move = *InDb.Skill(TEXT("ember_strike"));
		const float Two = B.RawDamage(0, 1, Move, EDmg::Fire, 1.f);
		const int32 EdgeTwo = B.EdgeFor(1);
		B.Damage(2, 999999, FLinearColor::White, TEXT(""));
		const float One = B.RawDamage(0, 1, Move, EDmg::Fire, 1.f);
		const int32 EdgeOne = B.EdgeFor(1);
		B.Damage(3, 999999, FLinearColor::White, TEXT(""));
		const float None = B.RawDamage(0, 1, Move, EDmg::Fire, 1.f);
		Check(FMath::IsNearlyEqual(Two / None, 0.6f, 0.02f) && FMath::IsNearlyEqual(One / None, 0.8f, 0.02f), TEXT("Storm Bells: each takes 20% off the damage to the Seraph"));
		Check(EdgeTwo == EdgeOne + 1 && EdgeOne == B.EdgeFor(1) + 1, TEXT("Storm Bells: each gives the Seraph 1 Edge"));
		B.Execute(Use(TEXT("ss_bells"), 1));
		Check(B.Units[2].HP == B.Units[2].MaxHP && B.Units[3].HP == B.Units[3].MaxHP, TEXT("Raise the Bells: both come back"));
		B.Damage(1, 99999999, FLinearColor::White, TEXT(""));
		Check(B.CheckEnd() && B.Result == EBattleResult::Victory, TEXT("Helpers fall with their boss: the fight is won"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren"), TEXT("isel") }, { TEXT("lumen"), TEXT("great_lantern"), TEXT("great_lantern"), TEXT("great_lantern") }, TEXT("lumen"), 9, 0);
		B.Units[0].Focus = B.Units[1].Focus = 2;
		B.Damage(3, 999999, FLinearColor::White, TEXT(""));
		Check(B.Units[0].Focus == 3 && B.Units[1].Focus == 3, TEXT("Great Lantern: breaking one gives the party 1 Focus each"));
		B.Units[2].HP = B.Units[2].MaxHP / 2 + B.Units[2].MaxHP / 4;
		const int32 HP = B.Units[2].HP;
		B.TickStartOfTurn(2);
		Check(FMath::IsNearlyEqual(B.Units[2].HP - HP, 0.02f * B.Units[2].MaxHP, 2.f), TEXT("Great Lanterns: two left heal Lumen 2% each turn"));
		B.Execute(Use(TEXT("lu_harvest"), 0));
		Check((!B.Units[0].Alive() || B.Units[0].Focus == 2) && (!B.Units[1].Alive() || B.Units[1].Focus == 2), TEXT("Harvest Faith: steals 1 Focus from everyone"));
	}
	{
		FBattle B;
		Setup(B, { TEXT("wren") }, { TEXT("demon_king") }, TEXT("demon_king"), 3, 1);
		B.Execute(Use(TEXT("dk_half_song"), 1));
		Check(!B.bTurnActive, TEXT("Half a Song: the Demon King holds back, his turn ends"));
	}
	{
		int32 Story = 0, Wrong = 0;
		for (const FEncounterDef& Fight : InDb.Encounters)
		{
			if (!Fight.bStory) { continue; }
			++Story;
			FBattle B;
			B.Start(InDb, Fight, 7);
			Wrong += B.EnemyLevel == Fight.Level && !Fight.Intro.IsEmpty() ? 0 : 1;
		}
		Check(Story == 6 && Wrong == 0, TEXT("6 story fights, each at its own level"));
	}
	{
		FString Low;
		for (const TPair<FString, FUnitDef>& Pair : InDb.Units)
		{
			if (Pair.Value.bEnemy || Pair.Value.MaxSP == 0) { continue; }
			for (int32 Level : { 90, 99 }) { const int32 SP = InDb.AtLevel(Pair.Value, Level).MaxSP; if (SP < 500) { Low += FString::Printf(TEXT(" %s %d"), *Pair.Key, SP); } }
		}
		const FItemDef* Ether = InDb.Items.FindByPredicate([](const FItemDef& Item) { return Item.Id == TEXT("ether"); });
		Check(Ether && Ether->SPFor(45) == 30 && Ether->SPFor(600) == FMath::RoundToInt(600 * Ether->Share) && Ether->SPFor(600) >= 120, TEXT("Ether: a share of max SP, at least 30"));
		FCombatDatabase Plain = InDb;
		Plain.Tuning.LateDamage = 1.f;
		Plain.Tuning.LateDamagePerLevel = 0.f;
		float Ratio[4] = {};
		for (int32 k = 0; k < 4; ++k)   // the boss at Lv 45 and 90, then a normal enemy at Lv 90, then the party
		{
			FEncounterDef Fight;
			Fight.Party = { TEXT("wren") };
			Fight.Enemies = { k == 2 ? TEXT("bramble_wolf") : TEXT("thornmother") };
			FBattle A, B;
			A.Start(InDb, Fight, 7, k == 0 ? 45 : 90);
			B.Start(Plain, Fight, 7, k == 0 ? 45 : 90);
			const int32 From = k == 3 ? 0 : 1;
			const FSkillDef& Hit = *InDb.Skill(TEXT("thorn_rain"));
			Ratio[k] = A.RawDamage(From, 1 - From, Hit, Hit.Type, 1.f) / B.RawDamage(From, 1 - From, Hit, Hit.Type, 1.f);
		}
		Check(FMath::IsNearlyEqual(Ratio[0], 1.f, 0.001f) && FMath::IsNearlyEqual(Ratio[1], InDb.Tuning.LateDamage + InDb.Tuning.LateDamagePerLevel * (90 - InDb.Tuning.LateLevel), 0.005f) && FMath::IsNearlyEqual(Ratio[2], 1.f, 0.001f) && FMath::IsNearlyEqual(Ratio[3], 1.f, 0.001f), TEXT("Late damage: only elites and bosses, only from Lv 61"));
		Check(Low.IsEmpty(), TEXT("End game (Lv 90 and up): everyone who uses SP has at least 500") + Low);
	}
	{
		// Skill cards: every status and every special rule of a skill must be written on it.
		FBattle B;
		int32 Cards = 0;
		TArray<FString> Missing, All;
		for (const FEncounterDef& Fight : InDb.Encounters)
		{
			B.Start(InDb, Fight, 7, 90);
			for (int32 i = 0; i < B.Units.Num(); ++i)
			{
				TArray<FString> Ids = B.Units[i].Def->BurstSkill.IsEmpty() ? TArray<FString>() : TArray<FString>({ B.Units[i].Def->BurstSkill });
				for (const FString& Id : B.Units[i].Def->Prefer) { Ids.AddUnique(Id); }
				for (const FString& Id : B.Units[i].Def->Skills) { Ids.AddUnique(Id); }
				for (const FPhaseDef& Phase : B.Units[i].Def->Phases) { for (const FString& Id : Phase.Skills) { Ids.AddUnique(Id); } }
				for (const FString& Id : Ids)
				{
					const FSkillDef& Skill = *InDb.Skill(Id);
					auto Written = [&B, i](const FSkillDef& Def) { FString Text; for (const FSkillLine& Line : B.SkillLines(i, Def)) { Text += FString::Printf(TEXT("    %s: %s\n"), *Line.Label, *Line.Text); } return Text; };
					const FString Text = Written(Skill);
					const FString Title = FString::Printf(TEXT("%s | %s | %s"), *B.Units[i].Def->Name, *Skill.Name, *FBattle::SkillKind(Skill));
					if (All.Contains(Title + TEXT("\n") + Text)) { continue; }
					All.Add(Title + TEXT("\n") + Text);
					++Cards;
					if (Skill.Kind == ESkillKind::Passive) { continue; }
					for (int32 k = 0; k < Skill.Specials.Num(); ++k)
					{
						FSkillDef Without = Skill;
						Without.Specials.RemoveAt(k);
						if (Skill.Specials[k] != TEXT("lastedge") && Written(Without) == Text) { Missing.AddUnique(Id + TEXT(" ") + Skill.Specials[k]); }
					}
					for (const FStatusApply& Apply : Skill.Statuses) { if (B.StatusText(i, Apply).IsEmpty()) { Missing.AddUnique(Id + TEXT(" ") + Combat::StatusName(Apply.Status)); } }
				}
			}
		}
		FFileHelper::SaveStringToFile(FString::Join(All, TEXT("\n")), *(FPaths::ProjectSavedDir() / TEXT("SkillCards.txt")));
		Check(Cards > 150 && Missing.Num() == 0, FString::Printf(TEXT("Skill cards: all %d say everything the skill does%s"), Cards, *FString::Join(Missing, TEXT(", "))));
	}
	Out.Add(FString::Printf(TEXT("%s"), Failures == 0 ? TEXT("ALL PASSED") : *FString::Printf(TEXT("%d FAILED"), Failures)));
	return Failures;
}
