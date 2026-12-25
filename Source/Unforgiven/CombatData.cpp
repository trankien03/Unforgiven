#include "CombatTypes.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// ---------------------------------------------------------------------------------------------
// Names and rules per status
// ---------------------------------------------------------------------------------------------

namespace
{
	struct FStatusInfo
	{
		const TCHAR* Name;
		const TCHAR* Short;
		bool bBad;
		bool bControl;
		int32 MaxStacks;     // 1 = does not stack
		int32 DefaultTurns;  // -1 = until used up / cured
	};

	// Same order as EStatus.
	const FStatusInfo GStatusInfo[] = {
		{ TEXT("Burn"),        TEXT("BRN"),   true,  false, 5,  3 },
		{ TEXT("Chill"),       TEXT("CHL"),   true,  false, 1,  3 },
		{ TEXT("Unsteady"),    TEXT("UNST"),  true,  false, 1,  3 },
		{ TEXT("Shock"),       TEXT("SHK"),   true,  false, 1,  1 },
		{ TEXT("Poison"),      TEXT("PSN"),   true,  false, 10, -1 },
		{ TEXT("Bleed"),       TEXT("BLD"),   true,  false, 1,  3 },
		{ TEXT("Blind"),       TEXT("BLN"),   true,  false, 1,  3 },
		{ TEXT("Silence"),     TEXT("SIL"),   true,  true,  1,  2 },
		{ TEXT("Sleep"),       TEXT("SLP"),   true,  true,  1,  3 },
		{ TEXT("Confusion"),   TEXT("CNF"),   true,  true,  1,  2 },
		{ TEXT("Charm"),       TEXT("CHM"),   true,  true,  1,  2 },
		{ TEXT("Fear"),        TEXT("FEAR"),  true,  true,  1,  2 },
		{ TEXT("Weaken"),      TEXT("WKN"),   true,  false, 1,  3 },
		{ TEXT("Brittle"),     TEXT("BRT"),   true,  false, 1,  3 },
		{ TEXT("Curse"),       TEXT("CRS"),   true,  false, 1,  3 },
		{ TEXT("Regen"),       TEXT("RGN"),   false, false, 1,  3 },
		{ TEXT("Haste"),       TEXT("HST"),   false, false, 1,  3 },
		{ TEXT("Ward"),        TEXT("WARD"),  false, false, 1,  -1 },
		{ TEXT("Bravery"),     TEXT("BRV"),   false, false, 1,  3 },
		{ TEXT("Protect"),     TEXT("PRT"),   false, false, 1,  3 },
		{ TEXT("Shell"),       TEXT("SHL"),   false, false, 1,  3 },
		{ TEXT("Keen"),        TEXT("KEEN"),  false, false, 1,  3 },
		{ TEXT("Veil"),        TEXT("VEIL"),  false, false, 1,  -1 },
		{ TEXT("Poise"),       TEXT("POISE"), false, false, 1,  3 },
		{ TEXT("Taunt"),       TEXT("TAUNT"), false, false, 1,  2 },
		{ TEXT("EvadeUp"),     TEXT("EVA+"),  false, false, 1,  2 },
		{ TEXT("Counter"),     TEXT("CNTR"),  false, false, 1,  1 },
		{ TEXT("Unbreakable"), TEXT("UNBRK"), false, false, 1,  2 },
		{ TEXT("SureDodge"),   TEXT("DODGE"), false, false, 1,  3 },
		{ TEXT("Overcharge"),  TEXT("OVRC"),  false, false, 1,  3 },
		{ TEXT("Empower"),     TEXT("EMPOWERED"), false, false, 1, -1 },
		{ TEXT("Defending"),   TEXT("DEF"),   false, false, 1,  1 },
		{ TEXT("Unraveled"),   TEXT("UNRV"),  false, false, 1,  3 },
		{ TEXT("Vigil"),       TEXT("VIGIL"), false, false, 1,  3 },
		{ TEXT("Oath"),        TEXT("OATH"),  false, false, 2,  -1 },
	};
	static_assert(UE_ARRAY_COUNT(GStatusInfo) == static_cast<int32>(EStatus::Count), "Status table must match EStatus");

	const TCHAR* GDmgNames[] = { TEXT("Slash"), TEXT("Pierce"), TEXT("Blunt"), TEXT("Fire"), TEXT("Ice"), TEXT("Wind"), TEXT("Electric"), TEXT("Light"), TEXT("Dark"), TEXT("Primordial"), TEXT("None") };

	const FStatusInfo& Info(EStatus Status)
	{
		return GStatusInfo[FMath::Clamp(static_cast<int32>(Status), 0, static_cast<int32>(EStatus::Count) - 1)];
	}
}

const TCHAR* Combat::DmgName(EDmg Type) { return GDmgNames[static_cast<int32>(Type)]; }

EDmg Combat::ParseDmg(const FString& Text)
{
	for (int32 i = 0; i < UE_ARRAY_COUNT(GDmgNames); ++i)
	{
		if (Text.Equals(GDmgNames[i], ESearchCase::IgnoreCase))
		{
			return static_cast<EDmg>(i);
		}
	}
	return EDmg::None;
}

const TCHAR* Combat::StatusName(EStatus Status) { return Info(Status).Name; }
const TCHAR* Combat::StatusShort(EStatus Status) { return Info(Status).Short; }
bool Combat::IsBad(EStatus Status) { return Info(Status).bBad; }
bool Combat::IsControl(EStatus Status) { return Info(Status).bControl; }
bool Combat::IsStacking(EStatus Status) { return Info(Status).MaxStacks > 1; }
int32 Combat::MaxStacks(EStatus Status) { return Info(Status).MaxStacks; }
int32 Combat::DefaultTurns(EStatus Status) { return Info(Status).DefaultTurns; }

EStatus Combat::ParseStatus(const FString& Text)
{
	for (int32 i = 0; i < static_cast<int32>(EStatus::Count); ++i)
	{
		if (Text.Equals(GStatusInfo[i].Name, ESearchCase::IgnoreCase))
		{
			return static_cast<EStatus>(i);
		}
	}
	return EStatus::Count;
}

// ---------------------------------------------------------------------------------------------
// Skill helpers: specials are "key" or "key:value"
// ---------------------------------------------------------------------------------------------

bool FSkillDef::Has(const FString& Key) const
{
	for (const FString& Special : Specials)
	{
		if (Special == Key || Special.StartsWith(Key + TEXT(":")))
		{
			return true;
		}
	}
	return false;
}

FString FSkillDef::Text(const FString& Key) const
{
	for (const FString& Special : Specials)
	{
		if (Special.StartsWith(Key + TEXT(":")))
		{
			return Special.RightChop(Key.Len() + 1);
		}
	}
	return FString();
}

float FSkillDef::Value(const FString& Key, float Default) const
{
	const FString Found = Text(Key);
	return Found.IsEmpty() ? Default : FCString::Atof(*Found);
}

const TCHAR* Combat::TierName(ETier Tier)
{
	static const TCHAR* Names[] = { TEXT(""), TEXT("Small"), TEXT("Normal"), TEXT("Heavy"), TEXT("Ultra"), TEXT("Burst") };
	return Names[static_cast<int32>(Tier)];
}

ETier FSkillDef::Tier() const
{
	if (Kind != ESkillKind::Damage) { return ETier::None; }
	if (bBurst)                     { return ETier::Burst; }
	const float Total = Power * Hits + 0.001f;   // only the guaranteed hits
	const bool bAll = Target == ETarget::AllEnemies;
	return Total >= (bAll ? 1.6f : 2.f) ? ETier::Ultra : Total >= (bAll ? 1.2f : 1.7f) ? ETier::Heavy : Total >= (bAll ? 0.9f : 1.2f) ? ETier::Normal : ETier::Small;
}

// ---------------------------------------------------------------------------------------------
// Levels
// ---------------------------------------------------------------------------------------------

int32* FUnitDef::Stat(const FString& Key)
{
	return Key == TEXT("str") ? &STR : Key == TEXT("dex") ? &DEX : Key == TEXT("mag") ? &MAG
		: Key == TEXT("end") ? &END : Key == TEXT("agi") ? &AGI : Key == TEXT("lck") ? &LCK : nullptr;
}

float FUnitDef::Mod(const TCHAR* Key) const
{
	float Sum = 0.f;
	const FString Prefix = FString(Key) + TEXT(":");
	for (const FString& Entry : Mods)
	{
		Sum += Entry.StartsWith(Prefix) ? FCString::Atof(*Entry.RightChop(Prefix.Len())) : 0.f;
	}
	return Sum;
}

FUnitDef FCombatDatabase::AtLevel(const FUnitDef& Base, int32 Level) const
{
	FUnitDef Unit = Base;
	Unit.Level = Level = FMath::Clamp(Level, 1, Combat::MaxLevel);
	static const TCHAR* StatKeys[] = { TEXT("str"), TEXT("dex"), TEXT("mag"), TEXT("end"), TEXT("agi"), TEXT("lck") };

	if (Unit.bEnemy)
	{
		// Enemies keep their shape and grow like a party member's main stat.
		auto Curve = [this](int32 L) { return FMath::Lerp(Tuning.EnemyCurve.X, Tuning.EnemyCurve.Y, (L - 1) / static_cast<float>(Combat::MaxLevel - 1)); };
		const float Scale = Curve(Level) / Curve(Base.Level);
		for (const TCHAR* Key : StatKeys)
		{
			int32& Value = *Unit.Stat(Key);
			Value = FMath::Clamp(FMath::RoundToInt(Value * Scale), 1, Combat::MaxStat);
		}
		Unit.Edge += Level < Tuning.LateLevel ? 0 : Unit.bBoss ? Tuning.LateEdgeBoss : Unit.bElite ? Tuning.LateEdge : 0;
		Unit.BaseHP = FMath::RoundToInt(Base.BaseHP * Scale * FMath::Max(0.5f, 1.f + Tuning.EnemyHPPerLevel * (Level - Base.Level))
			* ((Unit.bBoss || Unit.bElite) && Level >= Tuning.LateLevel ? Tuning.LateHP : 1.f));
		return Unit;
	}

	const float Progress = (Level - 1) / static_cast<float>(Combat::MaxLevel - 1);
	for (const TPair<FString, FVector2f>& Pair : Unit.Growth)
	{
		if (int32* Value = Unit.Stat(Pair.Key))
		{
			*Value = FMath::RoundToInt(FMath::Lerp(Pair.Value.X, Pair.Value.Y, Progress));
		}
	}
	for (const FFlameStats& Flame : Unit.Flames)
	{
		for (int32 At : Flame.Levels)
		{
			for (const FString& Key : Flame.Stats)
			{
				if (int32* Value = Unit.Stat(Key)) { *Value += Level >= At ? 1 : 0; }
			}
		}
	}
	// Wren's free points come last, at most 2 per stat each level. A point for a stat that is already full goes to the next one with room.
	static const TCHAR* Spill[] = { TEXT("mag"), TEXT("end"), TEXT("agi"), TEXT("lck"), TEXT("dex"), TEXT("str") };
	for (int32 Gained = 1; Gained < Level; ++Gained)
	{
		TMap<int32*, int32> Spent;
		auto Room = [&Spent](int32* Value) { return Value && *Value < Combat::MaxStat && Spent.FindRef(Value) < 2; };
		for (const FString& Key : Unit.Points)
		{
			int32* Value = Unit.Stat(Key);
			for (int32 i = 0; i < UE_ARRAY_COUNT(Spill) && !Room(Value); ++i) { Value = Unit.Stat(Spill[i]); }
			if (Room(Value))
			{
				++*Value;
				++Spent.FindOrAdd(Value);
			}
		}
	}
	for (const TCHAR* Key : StatKeys)
	{
		int32& Value = *Unit.Stat(Key);
		Value = FMath::Min(Value, Combat::MaxStat);
	}

	// Fill the 8 slots: Head Start, Riposte and Second Wind first, then learned skills, best first. Passives use a slot too.
	Unit.Skills.Reset();
	for (const TPair<FString, int32>& Pair : Unit.LearnedPassives)
	{
		if (Level >= Pair.Value) { Unit.Passives.AddUnique(Pair.Key); }
	}
	TArray<FString> Order;
	if (Tuning.bAICombos) { for (const FString& Id : Unit.PreferCombo) { Order.AddUnique(Id); } }
	for (const FString& Id : Unit.Prefer) { Order.AddUnique(Id); }
	for (const FString& Id : Order)
	{
		const FSkillDef* Found = Skill(Id);
		if (Found && Found->Unlock <= Level && Unit.Skills.Num() + Unit.PassiveSkills.Num() + Unit.Passives.Num() < Combat::SkillSlots)
		{
			(Found->Kind == ESkillKind::Passive ? Unit.PassiveSkills : Unit.Skills).Add(Id);
			if (Found->Kind == ESkillKind::Passive) { Unit.Mods.Append(Found->Specials); }
		}
	}
	if (Unit.MaxSP > 0)
	{
		Unit.MaxSP = FMath::RoundToInt((Unit.TopSP > 0 ? FMath::Lerp(static_cast<float>(Unit.MaxSP), static_cast<float>(Unit.TopSP), Progress) : Unit.MaxSP + Level) * (1.f + Unit.Mod(TEXT("p_maxsp"))));
	}
	return Unit;
}

// ---------------------------------------------------------------------------------------------
// JSON loading
// ---------------------------------------------------------------------------------------------

namespace
{
	double Num(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, double Default)
	{
		double Out = Default;
		Obj->TryGetNumberField(Key, Out);
		return Out;
	}

	int32 Int(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, int32 Default)
	{
		return static_cast<int32>(Num(Obj, Key, Default));
	}

	FString Str(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Default = FString())
	{
		FString Out = Default;
		Obj->TryGetStringField(Key, Out);
		return Out;
	}

	bool Bool(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, bool Default)
	{
		bool Out = Default;
		Obj->TryGetBoolField(Key, Out);
		return Out;
	}

	TArray<FString> StrArray(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key)
	{
		TArray<FString> Out;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Obj->TryGetArrayField(Key, Values))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				Out.Add(Value->AsString());
			}
		}
		return Out;
	}

	ETarget ParseTarget(const FString& Text)
	{
		if (Text == TEXT("all_enemies"))    return ETarget::AllEnemies;
		if (Text == TEXT("random_enemies")) return ETarget::RandomEnemies;
		if (Text == TEXT("ally"))           return ETarget::Ally;
		if (Text == TEXT("all_allies"))     return ETarget::AllAllies;
		if (Text == TEXT("self"))           return ETarget::Self;
		if (Text == TEXT("fallen_ally"))    return ETarget::FallenAlly;
		if (Text == TEXT("other_ally"))     return ETarget::OtherAlly;
		return ETarget::Enemy;
	}

	ESkillKind ParseKind(const FString& Text)
	{
		if (Text == TEXT("heal"))    return ESkillKind::Heal;
		if (Text == TEXT("buff"))    return ESkillKind::Buff;
		if (Text == TEXT("status"))  return ESkillKind::Status;
		if (Text == TEXT("utility")) return ESkillKind::Utility;
		if (Text == TEXT("passive")) return ESkillKind::Passive;
		return ESkillKind::Damage;
	}

	void ReadAffinity(const TSharedPtr<FJsonObject>& Obj, TMap<EDmg, float>& Out)
	{
		const TSharedPtr<FJsonObject>* AffinityObj = nullptr;
		if (Obj->TryGetObjectField(TEXT("affinity"), AffinityObj))
		{
			for (const auto& Pair : (*AffinityObj)->Values)
			{
				const EDmg Type = Combat::ParseDmg(FString(Pair.Key));
				if (static_cast<int32>(Type) < Combat::NumAffinityTypes)
				{
					Out.Add(Type, static_cast<float>(Pair.Value->AsNumber()));
				}
			}
		}
	}

	/** Party: a list of skill ids. Enemies: a list of { id, weight }. */
	void ReadSkills(const TSharedPtr<FJsonObject>& Obj, TArray<FString>& Ids, TArray<float>& Weights)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Obj->TryGetArrayField(TEXT("skills"), Values)) { return; }
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			const bool bObject = Value->Type == EJson::Object;
			Ids.Add(bObject ? Str(Value->AsObject(), TEXT("id")) : Value->AsString());
			Weights.Add(bObject ? static_cast<float>(Num(Value->AsObject(), TEXT("weight"), 1.0)) : 1.f);
		}
	}

	void ReadStances(const TSharedPtr<FJsonObject>& Obj, TArray<FStanceDef>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Obj->TryGetArrayField(TEXT("stances"), Values)) { return; }
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			FStanceDef& Stance = Out.AddDefaulted_GetRef();
			Stance.Name = Str(Value->AsObject(), TEXT("name"));
			ReadAffinity(Value->AsObject(), Stance.Affinity);
		}
	}

	void ReadUnit(const TSharedPtr<FJsonObject>& Obj, bool bEnemy, FUnitDef& Unit)
	{
		Unit.Id = Str(Obj, TEXT("id"));
		Unit.Name = Str(Obj, TEXT("name"), Unit.Id);
		Unit.bEnemy = bEnemy;
		Unit.bBoss = Bool(Obj, TEXT("boss"), false);
		Unit.bElite = Bool(Obj, TEXT("elite"), false);
		Unit.bGuest = Bool(Obj, TEXT("guest"), false);
		Unit.bBound = Bool(Obj, TEXT("bound"), false);
		Unit.bPerson = Bool(Obj, TEXT("person"), false);
		Unit.ReadMoves = Int(Obj, TEXT("readMoves"), 0);
		Unit.AllyShield = Num(Obj, TEXT("allyShield"), 0.0);
		Unit.AllyHeal = Num(Obj, TEXT("allyHeal"), 0.0);
		Unit.EdgePerAlly = Int(Obj, TEXT("edgePerAlly"), 0);
		Unit.DeathFocus = Int(Obj, TEXT("deathFocus"), 0);
		ReadStances(Obj, Unit.Stances);
		const TArray<TSharedPtr<FJsonValue>>* PhaseValues = nullptr;
		if (Obj->TryGetArrayField(TEXT("phases"), PhaseValues))
		{
			for (const TSharedPtr<FJsonValue>& Value : *PhaseValues)
			{
				const TSharedPtr<FJsonObject> PhaseObj = Value->AsObject();
				FPhaseDef& Phase = Unit.Phases.AddDefaulted_GetRef();
				Phase.Below = Num(PhaseObj, TEXT("below"), 0.5);
				Phase.Name = Str(PhaseObj, TEXT("name"));
				Phase.Line = Str(PhaseObj, TEXT("line"));
				Phase.Art = Str(PhaseObj, TEXT("art"));
				Phase.Edge = Int(PhaseObj, TEXT("edge"), 0);
				Phase.ReadMoves = Int(PhaseObj, TEXT("readMoves"), -1);
				ReadAffinity(PhaseObj, Phase.Affinity);
				ReadStances(PhaseObj, Phase.Stances);
				ReadSkills(PhaseObj, Phase.Skills, Phase.SkillWeights);
			}
		}
		Unit.Level = Int(Obj, TEXT("level"), 1);
		Unit.BaseHP = bEnemy ? Int(Obj, TEXT("hp"), 100) : Int(Obj, TEXT("baseHp"), 100);
		Unit.MaxSP = Int(Obj, TEXT("sp"), bEnemy ? 999 : 50);
		Unit.TopSP = Int(Obj, TEXT("spMax"), 0);
		Unit.STR = Int(Obj, TEXT("str"), 10);
		Unit.DEX = Int(Obj, TEXT("dex"), 10);
		Unit.MAG = Int(Obj, TEXT("mag"), 10);
		Unit.END = Int(Obj, TEXT("end"), 10);
		Unit.AGI = Int(Obj, TEXT("agi"), 10);
		Unit.LCK = Int(Obj, TEXT("lck"), 10);
		Unit.SPD = Int(Obj, TEXT("spd"), 100);
		Unit.Guard = Int(Obj, TEXT("guard"), 0);
		Unit.Edge = FMath::Max(1, Int(Obj, TEXT("edge"), 1));
		Unit.Phase2Edge = Int(Obj, TEXT("phase2Edge"), 0);
		Unit.Passives = StrArray(Obj, TEXT("passives"));
		Unit.Points = StrArray(Obj, TEXT("points"));
		Unit.Prefer = StrArray(Obj, TEXT("prefer"));
		Unit.PreferCombo = StrArray(Obj, TEXT("preferCombo"));
		const TSharedPtr<FJsonObject>* GrowthObj = nullptr;
		if (Obj->TryGetObjectField(TEXT("growth"), GrowthObj))
		{
			for (const auto& Pair : (*GrowthObj)->Values)
			{
				const TArray<TSharedPtr<FJsonValue>>& Range = Pair.Value->AsArray();
				if (Range.Num() >= 2)
				{
					Unit.Growth.Add(FString(Pair.Key), FVector2f(Range[0]->AsNumber(), Range[1]->AsNumber()));
				}
			}
		}
		const TSharedPtr<FJsonObject>* LearnedObj = nullptr;
		if (Obj->TryGetObjectField(TEXT("learned"), LearnedObj))
		{
			for (const auto& Pair : (*LearnedObj)->Values)
			{
				Unit.LearnedPassives.Add(FString(Pair.Key), static_cast<int32>(Pair.Value->AsNumber()));
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* FlameValues = nullptr;
		if (Obj->TryGetArrayField(TEXT("flames"), FlameValues))
		{
			for (const TSharedPtr<FJsonValue>& Value : *FlameValues)
			{
				FFlameStats& Flame = Unit.Flames.AddDefaulted_GetRef();
				Flame.Stats = StrArray(Value->AsObject(), TEXT("stats"));
				Flame.Name = Str(Value->AsObject(), TEXT("name"));
				Flame.Unlock = Int(Value->AsObject(), TEXT("unlock"), 1);
				ReadAffinity(Value->AsObject(), Flame.Affinity);
				const TArray<TSharedPtr<FJsonValue>>* Levels = nullptr;
				if (Value->AsObject()->TryGetArrayField(TEXT("levels"), Levels))
				{
					for (const TSharedPtr<FJsonValue>& Entry : *Levels) { Flame.Levels.Add(static_cast<int32>(Entry->AsNumber())); }
				}
			}
		}
		Unit.BlockChance = static_cast<float>(Num(Obj, TEXT("blockChance"), 0.0));
		Unit.Mechanic = Str(Obj, TEXT("mechanic"));
		Unit.BurstSkill = Str(Obj, TEXT("burst"));
		const EDmg Weapon = Combat::ParseDmg(Str(Obj, TEXT("weapon"), TEXT("Blunt")));
		Unit.Weapon = Weapon == EDmg::None ? EDmg::Blunt : Weapon;

		const TArray<TSharedPtr<FJsonValue>>* ColorValues = nullptr;
		if (Obj->TryGetArrayField(TEXT("color"), ColorValues) && ColorValues->Num() >= 3)
		{
			Unit.Color = FLinearColor((*ColorValues)[0]->AsNumber(), (*ColorValues)[1]->AsNumber(), (*ColorValues)[2]->AsNumber());
		}

		ReadAffinity(Obj, Unit.Affinity);

		ReadSkills(Obj, Unit.Skills, Unit.SkillWeights);
	}
}

FString FCombatDatabase::DefaultPath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("ProtoData/combat.json"));
}

bool FCombatDatabase::Load(const FString& Path, FString& OutError)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		OutError = FString::Printf(TEXT("Could not read %s"), *Path);
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("combat.json is not valid JSON: %s"), *Reader->GetErrorMessage());
		return false;
	}

	*this = FCombatDatabase();

	const TSharedPtr<FJsonObject>* TuningObj = nullptr;
	if (Root->TryGetObjectField(TEXT("tuning"), TuningObj))
	{
		const TSharedPtr<FJsonObject>& T = *TuningObj;
		FTuning& U = Tuning;
		U.DamageScale = Num(T, TEXT("damageScale"), U.DamageScale);
		U.HealScale = Num(T, TEXT("healScale"), U.HealScale);
		U.EnemyDamageMult = Num(T, TEXT("enemyDamageMult"), U.EnemyDamageMult);
		U.WeakMult = Num(T, TEXT("weakMult"), U.WeakMult);
		U.BreakMult = Num(T, TEXT("breakMult"), U.BreakMult);
		U.CritMult = Num(T, TEXT("critMult"), U.CritMult);
		U.DrainHeal = Num(T, TEXT("drainHeal"), U.DrainHeal);
		U.PoiseChance = Num(T, TEXT("poiseChance"), U.PoiseChance);
		U.PoiseEvade = Num(T, TEXT("poiseEvade"), U.PoiseEvade);
		U.PoiseMaxTurns = Int(T, TEXT("poiseMaxTurns"), U.PoiseMaxTurns);
		U.FlickerDelay = Int(T, TEXT("flickerDelay"), U.FlickerDelay);
		U.LossDelay = Int(T, TEXT("lossDelay"), U.LossDelay);
		U.DrainDelay = Int(T, TEXT("drainDelay"), U.DrainDelay);
		U.PassDelay = Int(T, TEXT("passDelay"), U.PassDelay);
		U.MaxPartyEdge = Int(T, TEXT("maxPartyEdge"), U.MaxPartyEdge);
		U.MaxSameSkill = Int(T, TEXT("maxSameSkill"), U.MaxSameSkill);
		U.AdvancePct = Num(T, TEXT("advancePct"), U.AdvancePct);
		U.EmpowerMaxHP = Num(T, TEXT("empowerMaxHP"), U.EmpowerMaxHP);
		U.RepelMaxHP = Num(T, TEXT("repelMaxHP"), U.RepelMaxHP);
		U.EmpowerMult = Num(T, TEXT("empowerMult"), U.EmpowerMult);
		const TArray<TSharedPtr<FJsonValue>>* EdgeValues = nullptr;
		if (T->TryGetArrayField(TEXT("edgeDamage"), EdgeValues) && EdgeValues->Num() > 0)
		{
			U.EdgeDamage.Reset();
			for (const TSharedPtr<FJsonValue>& Value : *EdgeValues)
			{
				U.EdgeDamage.Add(static_cast<float>(Value->AsNumber()));
			}
		}
		U.Shake = Num(T, TEXT("shake"), U.Shake);
		U.AttuneLevel = Int(T, TEXT("attuneLevel"), U.AttuneLevel);
		U.EvadeCap = Num(T, TEXT("evadeCap"), U.EvadeCap);
		U.EvadeCapPoise = Num(T, TEXT("evadeCapPoise"), U.EvadeCapPoise);
		U.CritCap = Num(T, TEXT("critCap"), U.CritCap);
		U.BaseHit = Num(T, TEXT("baseHit"), U.BaseHit);
		U.BaseCrit = Num(T, TEXT("baseCrit"), U.BaseCrit);
		U.DefendDelay = Int(T, TEXT("defendDelay"), U.DefendDelay);
		U.MaxFocus = Int(T, TEXT("maxFocus"), U.MaxFocus);
		U.BreakPush = Int(T, TEXT("breakPush"), U.BreakPush);
		U.FleeChance = Num(T, TEXT("fleeChance"), U.FleeChance);
		U.AIHealAt = Num(T, TEXT("aiHealAt"), U.AIHealAt);
		U.AIItemAt = Num(T, TEXT("aiItemAt"), U.AIItemAt);
		U.AIBrace = Num(T, TEXT("aiBrace"), U.AIBrace);
		U.AISwap = Num(T, TEXT("aiSwap"), U.AISwap);
		U.AICurious = Num(T, TEXT("aiCurious"), U.AICurious);
		U.LateEdgeBoss = Int(T, TEXT("lateEdgeBoss"), U.LateEdgeBoss);
		U.LateHP = Num(T, TEXT("lateHp"), U.LateHP);
		U.LateDamage = Num(T, TEXT("lateDamage"), U.LateDamage);
		U.LateDamagePerLevel = Num(T, TEXT("lateDamagePerLevel"), U.LateDamagePerLevel);
		U.DefendDamage = Num(T, TEXT("defendDamage"), U.DefendDamage);
		U.DefendEdge = Int(T, TEXT("defendEdge"), U.DefendEdge);
		U.bAIBraceEmpower = Bool(T, TEXT("aiBraceEmpower"), U.bAIBraceEmpower);
		U.bAITurtle = Bool(T, TEXT("aiTurtle"), U.bAITurtle);
		U.LateLevel = Int(T, TEXT("lateLevel"), U.LateLevel);
		U.LateEdge = Int(T, TEXT("lateEdge"), U.LateEdge);
		U.TurnDelay = Int(T, TEXT("turnDelay"), U.TurnDelay);
		U.PushLimit = Int(T, TEXT("pushLimit"), U.PushLimit);
		U.PushLimitBoss = Int(T, TEXT("pushLimitBoss"), U.PushLimitBoss);
		U.LevelStep = Num(T, TEXT("levelStep"), U.LevelStep);
		U.LevelMax = Num(T, TEXT("levelMax"), U.LevelMax);
		U.LevelCapBoss = Int(T, TEXT("levelCapBoss"), U.LevelCapBoss);
		U.PassiveCap = Num(T, TEXT("passiveCap"), U.PassiveCap);
		U.EnemyHPPerLevel = Num(T, TEXT("enemyHpPerLevel"), U.EnemyHPPerLevel);
		U.TwinBlood = Num(T, TEXT("twinBlood"), U.TwinBlood);
		U.ItemsPerBattle = Int(T, TEXT("itemsPerBattle"), U.ItemsPerBattle);
		const TArray<TSharedPtr<FJsonValue>>* CurveValues = nullptr;
		if (T->TryGetArrayField(TEXT("enemyCurve"), CurveValues) && CurveValues->Num() >= 2)
		{
			U.EnemyCurve = FVector2f((*CurveValues)[0]->AsNumber(), (*CurveValues)[1]->AsNumber());
		}
		const TArray<TSharedPtr<FJsonValue>>* LevelValues = nullptr;
		if (T->TryGetArrayField(TEXT("fightLevels"), LevelValues) && LevelValues->Num() > 0)
		{
			U.FightLevels.Reset();
			for (const TSharedPtr<FJsonValue>& Value : *LevelValues) { U.FightLevels.Add(static_cast<int32>(Value->AsNumber())); }
		}
		U.bAutoKnowsWeaknesses = Bool(T, TEXT("autoKnowsWeaknesses"), U.bAutoKnowsWeaknesses);
	}

	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Root->TryGetArrayField(TEXT("skills"), Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			FSkillDef Skill;
			Skill.Id = Str(Obj, TEXT("id"));
			Skill.Name = Str(Obj, TEXT("name"), Skill.Id);
			Skill.Desc = Str(Obj, TEXT("desc"));
			Skill.Kind = ParseKind(Str(Obj, TEXT("kind"), TEXT("damage")));
			Skill.Type = Combat::ParseDmg(Str(Obj, TEXT("type"), TEXT("None")));
			Skill.Target = ParseTarget(Str(Obj, TEXT("target"), TEXT("enemy")));
			Skill.SPCost = Int(Obj, TEXT("sp"), 0);
			Skill.HPCostPct = Num(Obj, TEXT("hp"), 0.0);
			Skill.FocusCost = Int(Obj, TEXT("focus"), 0);
			Skill.Power = Num(Obj, TEXT("power"), 0.0);
			Skill.Hits = FMath::Max(1, Int(Obj, TEXT("hits"), 1));
			Skill.BonusHits = Int(Obj, TEXT("bonus"), 0);
			Skill.bBurst = Bool(Obj, TEXT("burst"), false);
			Skill.bTelegraph = Bool(Obj, TEXT("telegraph"), false);
			Skill.Unlock = Int(Obj, TEXT("unlock"), 1);
			Skill.Flame = Str(Obj, TEXT("flame"));
			Skill.Specials = StrArray(Obj, TEXT("special"));

			const TArray<TSharedPtr<FJsonValue>>* StatusValues = nullptr;
			if (Obj->TryGetArrayField(TEXT("statuses"), StatusValues))
			{
				for (const TSharedPtr<FJsonValue>& StatusValue : *StatusValues)
				{
					const TSharedPtr<FJsonObject> StatusObj = StatusValue->AsObject();
					FStatusApply Apply;
					Apply.Status = Combat::ParseStatus(Str(StatusObj, TEXT("s")));
					Apply.Chance = Num(StatusObj, TEXT("c"), 1.0);
					Apply.Turns = Int(StatusObj, TEXT("t"), 0);
					Apply.Stacks = FMath::Max(1, Int(StatusObj, TEXT("n"), 1));
					Apply.Value = Num(StatusObj, TEXT("v"), 0.0);
					if (Apply.Status != EStatus::Count)
					{
						Skill.Statuses.Add(Apply);
					}
					else
					{
						OutError += FString::Printf(TEXT("Unknown status in skill %s. "), *Skill.Id);
					}
				}
			}
			Skills.Add(Skill.Id, Skill);
		}
	}

	for (const TCHAR* Section : { TEXT("party"), TEXT("enemies") })
	{
		if (Root->TryGetArrayField(Section, Values))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				FUnitDef Unit;
				ReadUnit(Value->AsObject(), FCString::Strcmp(Section, TEXT("enemies")) == 0, Unit);
				Units.Add(Unit.Id, Unit);
			}
		}
	}

	if (Root->TryGetArrayField(TEXT("items"), Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			FItemDef Item;
			Item.Id = Str(Obj, TEXT("id"));
			Item.Name = Str(Obj, TEXT("name"), Item.Id);
			Item.Effect = Str(Obj, TEXT("effect"));
			Item.Amount = Num(Obj, TEXT("amount"), 0.0);
			Item.Share = Num(Obj, TEXT("share"), 0.0);
			Item.Count = Int(Obj, TEXT("count"), 0);
			Items.Add(Item);
		}
	}

	if (Root->TryGetArrayField(TEXT("encounters"), Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			FEncounterDef Encounter;
			Encounter.Id = Str(Obj, TEXT("id"));
			Encounter.Name = Str(Obj, TEXT("name"), Encounter.Id);
			Encounter.Enemies = StrArray(Obj, TEXT("enemies"));
			Encounter.Level = Int(Obj, TEXT("level"), Tuning.FightLevels[0]);
			Encounter.Party = StrArray(Obj, TEXT("party"));
			Encounter.Guests = StrArray(Obj, TEXT("guests"));
			Encounter.bStory = Bool(Obj, TEXT("story"), false);
			Encounter.Intro = Str(Obj, TEXT("intro"));
			Encounter.Reserve = StrArray(Obj, TEXT("reserve"));
			Encounters.Add(Encounter);
		}
	}

	// Check references, so a typo in the JSON is reported instead of silently ignored.
	for (const TPair<FString, FUnitDef>& Pair : Units)
	{
		TArray<const TArray<FString>*> Lists = { &Pair.Value.Skills, &Pair.Value.Prefer, &Pair.Value.PreferCombo };
		for (const FPhaseDef& Phase : Pair.Value.Phases) { Lists.Add(&Phase.Skills); }
		for (const TArray<FString>* List : Lists)
		{
			for (const FString& SkillId : *List)
			{
				if (!Skills.Contains(SkillId))
				{
					OutError += FString::Printf(TEXT("%s uses unknown skill '%s'. "), *Pair.Key, *SkillId);
				}
			}
		}
	}
	for (const FEncounterDef& Encounter : Encounters)
	{
		for (const TArray<FString>* List : { &Encounter.Enemies, &Encounter.Party, &Encounter.Guests, &Encounter.Reserve })
		{
			for (const FString& UnitId : *List)
			{
				if (!Units.Contains(UnitId))
				{
					OutError += FString::Printf(TEXT("Encounter %s uses unknown unit '%s'. "), *Encounter.Id, *UnitId);
				}
			}
		}
	}
	return Encounters.Num() > 0 && Units.Num() > 0;
}
