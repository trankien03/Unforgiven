#include "BattleGameMode.h"

#include "BattleStage.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "Async/ParallelFor.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
	/** -SimOut=Name.txt gives each simulator run its own file, so several can run at once. */
	FString SimFile()
	{
		FString Name = TEXT("SimResults.txt");
		FParse::Value(FCommandLine::Get(), TEXT("SimOut="), Name);
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Name);
	}
}

ABattleGameMode::ABattleGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	DefaultPawnClass = nullptr;   // no character: the whole prototype is the HUD
	HUDClass = ABattleHUD::StaticClass();
}

void ABattleGameMode::BeginPlay()
{
	Super::BeginPlay();
	for (TActorIterator<ABattleStage> It(GetWorld()); It; ++It) { StageActor = *It; break; }
	LoadData();
	if (FApp::CanEverRender())
	{
		LoadArt(TEXT("ProtoData/Art"), TEXT(""));
		LoadArt(TEXT("ProtoData/UI"), TEXT("UI/"));
		LoadArt(TEXT("ProtoData/Bust"), TEXT("Bust/"));
		LoadArt(TEXT("ProtoData/Fx"), TEXT("Fx/"));
		LoadFaces();
		LoadShows();
		LoadFonts();
		UE_LOG(LogTemp, Log, TEXT("Unforgiven: loaded %d pictures."), Art.Num());
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("RulesTest")) && bLoaded)
	{
		TArray<FString> Lines;
		FBattle::RulesTest(Db, Lines);
		FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")), *FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("RulesTest.txt")));
		GEngine->Exec(GetWorld(), TEXT("quit"));
		return;
	}

	int32 SimCount = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("SimBattles="), SimCount) && SimCount > 0 && bLoaded)
	{
		FString Only;
		FParse::Value(FCommandLine::Get(), TEXT("SimEncounter="), Only);
		// -SimData=<folder> compares every .json in it (balance variants) in one launch.
		FString Folder;
		TArray<FString> Variants;
		if (FParse::Value(FCommandLine::Get(), TEXT("SimData="), Folder))
		{
			IFileManager::Get().FindFiles(Variants, *(Folder / TEXT("*.json")), true, false);
			Variants.Sort();
		}
		if (Variants.Num() == 0)
		{
			RunSimulation(SimCount, Only);
		}
		FString All;
		for (const FString& Variant : Variants)
		{
			FString Error;
			if (Db.Load(Folder / Variant, Error))
			{
				RunSimulation(SimCount, Only);
			}
			FString Text;
			FFileHelper::LoadFileToString(Text, *SimFile());
			All += FString::Printf(TEXT("=== %s %s\n%s\n"), *Variant, *Error, *Text);
		}
		if (!All.IsEmpty())
		{
			FFileHelper::SaveStringToFile(All, *SimFile());
		}
		GEngine->Exec(GetWorld(), TEXT("quit"));
		return;
	}

	FString First;
	if (FParse::Value(FCommandLine::Get(), TEXT("Encounter="), First))
	{
		for (int32 i = 0; i < Db.Encounters.Num(); ++i)
		{
			EncounterIndex = Db.Encounters[i].Id == First ? i : EncounterIndex;
		}
	}
	int32 FirstLevel = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("Level="), FirstLevel))
	{
		LevelIndex = FMath::Max(0, Db.Tuning.FightLevels.Find(FirstLevel));
	}
	bShots = FParse::Param(FCommandLine::Get(), TEXT("ProtoShots"));
	bMenuTest = FParse::Param(FCommandLine::Get(), TEXT("MenuTest"));
	bShotMain = FParse::Param(FCommandLine::Get(), TEXT("ShotMain"));
	LoadProgress();
	if (!bLoaded)
	{
		return;   // the HUD shows what is wrong with combat.json
	}
	if (bMenuTest || (First.IsEmpty() && !bShots && Stage().bStartOnMainMenu))
	{
		GoToMainMenu();
		return;
	}
	if (First.IsEmpty() && !bShots)
	{
		const int32 Chosen = Db.Encounters.IndexOfByPredicate([this](const FEncounterDef& Fight) { return Fight.Id == Stage().FirstStage; });
		EncounterIndex = FMath::Max(0, Chosen);
	}
	StartEncounter(EncounterIndex);
	Battle.bAutoParty = false;   // screenshot mode: the first shot shows the menu, then auto-play takes over
}

/** Loads one picture. Up to PixelArtHeight it is pixel art and gets doubled with hard edges, so it stays crisp in any window size. */
bool ABattleGameMode::LoadPicture(const FString& File, const FString& Name, int32 PixelArtHeight)
{
	FImage Picture;
	if (!FImageUtils::LoadImage(*File, Picture)) { return false; }
	auto Keep = [this](const FImage& From, const FString& Key)
	{
		if (UTexture2D* Texture = FImageUtils::CreateTexture2DFromImage(From))
		{
			Texture->AddressX = Texture->AddressY = TA_Clamp;   // or the far edge shows as a thin line
			Texture->UpdateResource();
			Art.Add(Key, Texture);
		}
	};
	if (!Name.Contains(TEXT("/")) && Picture.SizeY <= 800)
	{
		// How much of the picture is painted: that is how big a monster is on the field.
		FImage Seen;
		Picture.CopyTo(Seen, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		const TArrayView64<const FColor> All = static_cast<const FImage&>(Seen).AsBGRA8();
		FIntRect Box(Seen.SizeX, Seen.SizeY, 0, 0);
		for (int32 Y = 0; Y < Seen.SizeY; ++Y) { for (int32 X = 0; X < Seen.SizeX; ++X) { if (All[static_cast<int64>(Y) * Seen.SizeX + X].A > 40) { Box.Include(FIntPoint(X, Y)); } } }
		UsedSize.Add(Name, FVector2D(FMath::Max(1, Box.Width()), FMath::Max(1, Box.Height())));
	}
	if ((Name.StartsWith(TEXT("Anim/")) && Picture.SizeY > ABattleStage::TallFrame * 6) || Name.StartsWith(TEXT("Fx/skills/")))
	{
		// The tall fighters have small pixels already: one of them is one screen pixel in a 1920 x 1080 window.
		PixelArt.Add(Name);
		Fine.Add(Name);
		Keep(Picture, Name);
		return true;
	}
	if (Picture.SizeY <= PixelArtHeight)
	{
		Picture.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		const int32 Times = Name.StartsWith(TEXT("Bust/")) ? 3 : 2;   // see TexelsPerPixel
		FImage Bigger(Picture.SizeX * Times, Picture.SizeY * Times, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		const TArrayView64<const FColor> From = static_cast<const FImage&>(Picture).AsBGRA8();
		const TArrayView64<FColor> To = Bigger.AsBGRA8();
		ParallelFor(Bigger.SizeY, [&](int32 Y)
		{
			const FColor* Row = &From[static_cast<int64>(Y / Times) * Picture.SizeX];
			FColor* Out = &To[static_cast<int64>(Y) * Bigger.SizeX];
			for (int32 X = 0; X < Bigger.SizeX; ++X) { Out[X] = Row[X / Times]; }
		});
		PixelArt.Add(Name);
		Keep(Bigger, Name);
		return true;
	}
	// Keep the full size, a half and a quarter: a big picture drawn small looks jagged.
	for (const TCHAR* Size : { TEXT(""), TEXT("@2"), TEXT("@4") })
	{
		if (*Size)
		{
			FImage Half;
			Picture.ResizeTo(Half, FMath::Max(1, Picture.SizeX / 2), FMath::Max(1, Picture.SizeY / 2), ERawImageFormat::BGRA8, EGammaSpace::sRGB);
			Picture = MoveTemp(Half);
		}
		Keep(Picture, Name + Size);
	}
	return true;
}

void ABattleGameMode::LoadArt(const FString& Folder, const FString& Prefix)
{
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / Folder);
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Path / TEXT("*.png")), true, false);
	for (const FString& File : Files)
	{
		LoadPicture(Path / File, Prefix + FPaths::GetBaseFilename(File), Prefix == TEXT("UI/") ? 0 : 400);   // the frames of the interface are smooth
	}
}

/** Animation sheets are big, so only the ones this fight needs are in memory. */
void ABattleGameMode::LoadSheets()
{
	if (!FApp::CanEverRender()) { return; }
	TSet<FString> Needed;
	for (const FCombatant& Unit : Battle.Units)
	{
		Needed.Add(TEXT("Anim/") + Unit.Def->Id);
		for (const auto& Phase : Unit.Def->Phases) { if (!Phase.Art.IsEmpty()) { Needed.Add(TEXT("Anim/") + Phase.Art); } }
	}
	for (auto It = Art.CreateIterator(); It; ++It)
	{
		FString Name = It.Key();
		Name.RemoveFromEnd(TEXT("@2"));
		Name.RemoveFromEnd(TEXT("@4"));
		if ((Name.StartsWith(TEXT("Anim/")) && !Needed.Contains(Name)) || Name.StartsWith(TEXT("Fx/skills/"))) { PixelArt.Remove(Name); Fine.Remove(Name); It.RemoveCurrent(); }
	}
	for (const FString& Name : Needed)
	{
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("ProtoData") / Name + TEXT(".png"));
		if (!OwnPicture(Name) && !Art.Contains(Name) && FPaths::FileExists(File)) { LoadPicture(File, Name, 2100); }
	}
}

void ABattleGameMode::LoadSkillSheet(const FString& Id)
{
	const FString Name = TEXT("Fx/skills/") + Id;
	if (FApp::CanEverRender() && !OwnPicture(Name) && !Art.Contains(Name))
	{
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("ProtoData") / Name + TEXT(".png"));
		if (FPaths::FileExists(File)) { LoadPicture(File, Name, 0); }
	}
}

void ABattleGameMode::LoadShows()
{
	FString Text;
	TSharedPtr<FJsonObject> Json;
	FFileHelper::LoadFileToString(Text, *FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("ProtoData/skill_anims.json")));
	Shows.Reset();
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json) { return; }   // without the file every skill plays like before
	for (const auto& Pair : Json->Values)
	{
		const TSharedPtr<FJsonObject>* One;
		const TArray<TSharedPtr<FJsonValue>> *Frames, *Seconds;
		if (!Pair.Value->TryGetObject(One) || !(*One)->TryGetArrayField(TEXT("frames"), Frames) || !(*One)->TryGetArrayField(TEXT("seconds"), Seconds) || Frames->Num() == 0 || Frames->Num() != Seconds->Num()) { continue; }
		FSkillShow Show;
		for (int32 i = 0; i < Frames->Num(); ++i)
		{
			Show.Frames.Add(FMath::Clamp(static_cast<int32>((*Frames)[i]->AsNumber()), 0, 35));
			Show.Seconds.Add(FMath::Clamp(static_cast<float>((*Seconds)[i]->AsNumber()), 0.01f, 2.f));
		}
		double Number = 0.0;
		if ((*One)->TryGetNumberField(TEXT("hit"), Number)) { Show.Hit = FMath::Clamp(static_cast<float>(Number), 0.05f, 3.f); }
		if ((*One)->TryGetNumberField(TEXT("life"), Number)) { Show.Life = FMath::Clamp(static_cast<float>(Number), 0.2f, 2.f); }
		(*One)->TryGetStringField(TEXT("move"), Show.Move);
		(*One)->TryGetBoolField(TEXT("all"), Show.bAll);
		(*One)->TryGetBoolField(TEXT("fly"), Show.bFly);
		Shows.Add(FString(Pair.Key), MoveTemp(Show));
	}
}

void ABattleGameMode::LoadFaces()
{
	FString Text;
	TSharedPtr<FJsonObject> Json;
	FFileHelper::LoadFileToString(Text, *FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("ProtoData/faces.json")));
	Faces.Reset();
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json) { return; }
	for (const auto& Pair : Json->Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Numbers;
		if (Pair.Value->TryGetArray(Numbers) && Numbers->Num() == 3)
		{
			Faces.Add(FString(Pair.Key), FVector((*Numbers)[0]->AsNumber(), (*Numbers)[1]->AsNumber(), FMath::Clamp((*Numbers)[2]->AsNumber(), 0.05, 1.0)));
		}
	}
}

FVector ABattleGameMode::FaceIn(const FString& Name) const
{
	const FVector* Found = Faces.Find(Name);
	return Found ? *Found : FVector(0.5, 0.30, 0.40);
}

/**
 * Your own fonts first (ProtoData/Fonts/text.ttf and bold.ttf), then Palatino, which Windows has, then the engine's Roboto.
 * Palatino is only read from the PC, not shipped: a finished game needs a font it may include.
 */
void ABattleGameMode::LoadFonts()
{
	const FString Own = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("ProtoData/Fonts"));
	const FString Windows = FPlatformMisc::GetEnvironmentVariable(TEXT("WINDIR")) / TEXT("Fonts");
	const FString Engine = FPaths::ConvertRelativePathToFull(FPaths::EngineContentDir() / TEXT("Slate/Fonts"));
	auto Pick = [this](std::initializer_list<FString> Files) -> UFont*
	{
		for (const FString& File : Files)
		{
			if (FPaths::FileExists(File))
			{
				UFont* Font = NewObject<UFont>(this);
				Font->FontCacheType = EFontCacheType::Runtime;
				Font->GetMutableInternalCompositeFont() = FCompositeFont(NAME_None, File, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
				return Font;
			}
		}
		return nullptr;
	};
	if (Stage().TextFont) { TextFont = Stage().TextFont; }
	else { TextFont = Pick({ Own / TEXT("text.ttf"), Windows / TEXT("pala.ttf"), Engine / TEXT("Roboto-Regular.ttf") }); }
	if (Stage().BoldFont) { BoldFont = Stage().BoldFont; }
	else { BoldFont = Pick({ Own / TEXT("bold.ttf"), Windows / TEXT("palab.ttf"), Engine / TEXT("Roboto-Bold.ttf") }); }
}

void ABattleGameMode::LoadData()
{
	FString Error;
	bLoaded = Db.Load(FCombatDatabase::DefaultPath(), Error);
	Db.Tuning.bAICombos = true;   // you play with the combo skills in your slots; the simulator sets this per test player
	LoadMessage = bLoaded
		? (Error.IsEmpty() ? FString::Printf(TEXT("Loaded combat.json: %d skills, %d units, %d fights."), Db.Skills.Num(), Db.Units.Num(), Db.Encounters.Num()) : TEXT("combat.json warnings: ") + Error)
		: TEXT("Could not load combat.json: ") + Error;
	UE_LOG(LogTemp, Log, TEXT("Unforgiven: %s"), *LoadMessage);
}

/** Loads the painting behind a stage. The main menu shows it too. */
void ABattleGameMode::ShowBackdrop(int32 Index)
{
	if (!FApp::CanEverRender() || !Db.Encounters.IsValidIndex(Index)) { return; }
	const FString& Id = Db.Encounters[Index].Id;
	if (UTexture2D* Own = OwnPicture(TEXT("Backgrounds/") + Id))
	{
		BackdropFor.Reset();
		Backdrop = Own;
		return;
	}
	const FString Painting = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("ProtoData/Backgrounds") / Id + TEXT(".png"));
	if (BackdropFor == Painting) { return; }
	BackdropFor = Painting;
	const bool bThere = FPaths::FileExists(Painting) && LoadPicture(Painting, TEXT("Backdrop"), 600);
	Backdrop = bThere ? Art.FindRef(TEXT("Backdrop")) : nullptr;
}

void ABattleGameMode::StartEncounter(int32 Index)
{
	if (!Db.Encounters.IsValidIndex(Index))
	{
		return;
	}
	EncounterIndex = Index;
	Screen = EScreen::Battle;
	bPaused = bHelp = false;
	ChoiceCursor = 0;
	ScreenAge = ResultAge = 0.f;
	ShowBackdrop(Index);
	const bool bWasAuto = Battle.bAutoParty;
	Battle = FBattle();
	Battle.Start(Db, Db.Encounters[Index], FMath::Rand(), FightLevel(), PartyOffset);
	Battle.bAutoParty = bWasAuto;
	LoadSheets();
	Battle.Log.Add(LoadMessage);
	Menu = EMenu::Root;
	RootIndex = ListIndex = TargetCursor = 0;
	ResetShow();
	Pause = 0.5f;
}

void ABattleGameMode::ResetShow()
{
	Floats.Reset();
	Effects.Reset();
	Motions.Init(FMotion(), Battle.Units.Num());
	Waiting.Reset();
	CutIn = FCutIn();
	SpotUnit = INDEX_NONE;
	SpotIn = 0.f;
	SeenActs = 0;
	HitDelay = 0.f;
	Shakes.Init(FShake(), Battle.Units.Num());
	ScreenShake = FShake();
}

// =============================================================================================
// Shaking
// =============================================================================================

namespace
{
	constexpr float ShakeSeconds = 0.45f;
}

/** A new hit restarts the shake, but a small one never cuts a strong one short. */
void ABattleGameMode::FShake::Start(float NewStrength)
{
	const float Left = Strength * FMath::Square(FMath::Max(0.f, 1.f - Age / ShakeSeconds));
	if (NewStrength > Left)
	{
		Strength = NewStrength;
		Age = 0.f;
	}
}

FVector2D ABattleGameMode::FShake::Offset(float Pixels) const
{
	if (Strength <= 0.f || Age >= ShakeSeconds)
	{
		return FVector2D::ZeroVector;
	}
	const float Size = Pixels * Strength * FMath::Square(1.f - Age / ShakeSeconds);
	return FVector2D(Size * FMath::Cos(Age * 75.f), 0.4f * Size * FMath::Sin(Age * 95.f));   // mostly sideways, about 12 swings a second
}

FVector2D ABattleGameMode::UnitShake(int32 Index) const
{
	FVector2D Out = Shakes.IsValidIndex(Index) ? Shakes[Index].Offset(16.f) : FVector2D::ZeroVector;
	if (Battle.Units.IsValidIndex(Index) && Battle.Units[Index].Alive() && !Battle.Units[Index].Charging.IsEmpty())
	{
		Out.X += 2.f * FMath::Sin(GetWorld()->GetTimeSeconds() * 45.f);   // trembles while it gathers power
	}
	return Out * Db.Tuning.Shake * Stage().Shaking;
}

// =============================================================================================
// Frame loop
// =============================================================================================

void ABattleGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ScreenAge += DeltaSeconds;
	CursorAge += DeltaSeconds;
	if (PC)
	{
		SetUpMouse(PC);
		FindMouse(PC);
		if (bMenuTest) { RunMenuTest(PC, DeltaSeconds); }
		HandleGlobalKeys(PC);
	}
	// -ShotMain: one picture of the first screen, whatever it is, then quit.
	if (bShotMain)
	{
		ShotClock += DeltaSeconds;
		if (ShotClock > 4.f && ShotIndex == 0) { ++ShotIndex; FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ProtoShots/main.png")), true, false); }
		if (ShotClock > 5.f) { bShotMain = false; GEngine->Exec(GetWorld(), TEXT("quit")); }
	}
	if (!bLoaded)
	{
		return;
	}
	if ((PC && HandleScreens(PC)) || Screen == EScreen::MainMenu)
	{
		return;   // a menu is open: the battle stands still
	}
	UpdateShots(DeltaSeconds);

	// Floating numbers: take new popups, age old ones.
	for (FFloatText& Float : Floats)
	{
		Float.Age += DeltaSeconds * SpeedSetting;
	}
	Floats.RemoveAll([](const FFloatText& Float) { return Float.Age > FloatSeconds; });
	for (FShake& Shake : Shakes) { Shake.Age += DeltaSeconds; }
	ScreenShake.Age += DeltaSeconds;
	const float ShowSeconds = DeltaSeconds * FMath::Sqrt(static_cast<float>(SpeedSetting));   // a faster battle speeds the show up too, but less
	for (FMotion& Motion : Motions) { Motion.Act += ShowSeconds; Motion.Hurt += ShowSeconds; }
	CutIn.Age += ShowSeconds;
	HitDelay = FMath::Max(0.f, HitDelay - ShowSeconds);
	for (FWaiting& One : Waiting) { One.Wait -= ShowSeconds; }
	PlayActs();

	// The portrait slides out before the next one slides in.
	const bool bTurn = Battle.Units.IsValidIndex(Battle.Current) && Battle.Result == EBattleResult::Ongoing;
	if (SpotIn <= 0.f) { SpotUnit = bTurn ? Battle.Current : INDEX_NONE; }
	SpotIn = FMath::Clamp(SpotIn + ShowSeconds * (bTurn && SpotUnit == Battle.Current ? 5.5f : -9.f), 0.f, 1.f);

	for (const FPopup& Popup : Battle.Popups) { Waiting.Add({ Popup, HitDelay }); }
	Battle.Popups.Reset();
	TArray<FPopup> Now;
	for (const FWaiting& One : Waiting) { if (One.Wait <= 0.f) { Now.Add(One.Popup); } }
	Waiting.RemoveAll([](const FWaiting& One) { return One.Wait <= 0.f; });
	for (const FPopup& Popup : Now)
	{
		if (Popup.Shake > 0.f && Motions.IsValidIndex(Popup.Unit)) { Motions[Popup.Unit].Hurt = 0.f; }
		if (Popup.Shake > 0.f && Shakes.IsValidIndex(Popup.Unit)) { Shakes[Popup.Unit].Start(Popup.Shake); }
		if (Popup.bShakeScreen) { ScreenShake.Start(1.f); }
		FFloatText& Float = Floats.AddDefaulted_GetRef();
		Float.Unit = Popup.Unit;
		Float.Text = Popup.Text;
		Float.Color = Popup.Color;
		// The first free row, so two texts on one unit never cover each other.
		auto Taken = [&](int32 Row) { return Floats.ContainsByPredicate([&](const FFloatText& Other) { return &Other != &Float && Other.Unit == Popup.Unit && Other.Row == Row; }); };
		while (Taken(Float.Row)) { ++Float.Row; }
	}
	for (FEffect& Effect : Effects) { Effect.Age += ShowSeconds; }
	Effects.RemoveAll([](const FEffect& Effect) { return Effect.Age > 2.f; });
	for (const FFx& Fx : Battle.Fx)
	{
		// A few hits on one unit follow each other instead of sitting on top of each other.
		int32 Before = 0;
		for (const FEffect& Other : Effects) { Before += Other.Fx.Unit == Fx.Unit && Other.Act == SeenActs && Other.Age <= -HitDelay ? 1 : 0; }
		if (Before >= 6) { continue; }
		FEffect& Effect = Effects.AddDefaulted_GetRef();
		Effect.Fx = Fx;
		Effect.Age = -HitDelay - 0.09f * Before;
		Effect.Seed = FMath::Rand();
		Effect.From = Battle.LastActor;
		Effect.Act = SeenActs;
	}
	Battle.Fx.Reset();

	if (Battle.Result != EBattleResult::Ongoing)
	{
		if (ResultAge == 0.f && Battle.Result == EBattleResult::Victory && !bShots)
		{
			Cleared.Add(Db.Encounters[EncounterIndex].Id);
			SaveProgress();
		}
		ResultAge += DeltaSeconds;
		if (PC && ResultWindowAge() > ResultWait)
		{
			const TArray<FString> Choices = ResultChoices();
			if (ReadMenu(PC, ChoiceCursor, Choices.Num(), true) == EPress::Confirm && Choices.IsValidIndex(ChoiceCursor)) { PickResult(Choices[ChoiceCursor]); }
		}
		return;
	}
	if (Battle.bAwaitingInput)
	{
		if (Battle.bAutoParty)
		{
			Battle.Submit(Battle.ChooseAI(Battle.Current));
			Pause = 0.8f;
		}
		else if (PC)
		{
			HandleMenuKeys(PC);
		}
		return;
	}

	Pause -= DeltaSeconds * SpeedSetting;
	if (Pause > 0.f)
	{
		return;
	}
	Battle.Advance();
	if (Battle.bAwaitingInput)
	{
		Menu = EMenu::Root;
		ListIndex = TargetCursor = 0;
		RootIndex = FMath::Min(RootIndex, RootOptions().Num() - 1);
	}
	else
	{
		Pause = 0.8f;
	}
}

/** A new skill was used: the user swings or casts now, and the numbers and effects wait until the blow lands. */
void ABattleGameMode::PlayActs()
{
	if (Battle.LastAct.Count == SeenActs || !Motions.IsValidIndex(Battle.LastActor))
	{
		return;
	}
	SeenActs = Battle.LastAct.Count;
	const bool bWeapon = Battle.LastAct.bWeapon, bBig = Battle.LastAct.bBig;
	FMotion& Motion = Motions[Battle.LastActor];
	Motion.bWeapon = bWeapon;
	Motion.Act = bBig ? -CutInSeconds : 0.f;   // after the band
	Motion.Skill = Battle.LastAct.Id;
	const FSkillShow* Show = Shows.Find(Battle.LastAct.Id);
	if (Show) { LoadSkillSheet(Battle.LastAct.Id); }
	const float Before = bBig ? CutInSeconds : 0.f;
	HitDelay = Before + (Show ? Show->Hit + (Show->bFly ? FlightSeconds : 0.f) : bWeapon ? 0.3f : 0.68f);
	Pause = FMath::Max(Pause, Show ? FMath::Max(HitDelay + Show->Life * 0.75f, Before + Show->Length()) + 0.1f : bBig ? 2.7f : 1.2f);
	if (bBig)
	{
		CutIn.Unit = Battle.LastActor;
		CutIn.Name = Battle.LastAct.Name;
		CutIn.Type = Battle.LastAct.Type;
		CutIn.Age = 0.f;
	}
}

void ABattleGameMode::HandleGlobalKeys(const APlayerController* PC)
{
	if (PC->WasInputKeyJustPressed(EKeys::F5))
	{
		const bool bWasInMenu = Screen == EScreen::MainMenu || !bLoaded;
		LoadData();
		EncounterIndex = FMath::Clamp(EncounterIndex, 0, FMath::Max(0, Db.Encounters.Num() - 1));
		LevelIndex = FMath::Clamp(LevelIndex, 0, FMath::Max(0, Db.Tuning.FightLevels.Num() - 1));
		if (!bLoaded || bWasInMenu) { GoToMainMenu(); }   // with a broken combat.json the HUD shows the reason
		else { StartEncounter(EncounterIndex); }
		return;
	}
	if (!bLoaded || bHelp)
	{
		return;
	}
	const bool bInBattle = Screen == EScreen::Battle;
	const bool bMenuKey = PC->WasInputKeyJustPressed(EKeys::M) || PC->WasInputKeyJustPressed(EKeys::Tab);
	if (bInBattle && (bMenuKey || (!bPaused && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton) && ZoneUnderMouse() == MenuButton)))
	{
		if (HasResult()) { GoToMainMenu(); return; }
		bPaused = !bPaused;
		ChoiceCursor = 0;
		return;
	}
	if (bPaused)
	{
		return;
	}
	const FKey Fights[] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine };
	for (int32 i = 0; i < UE_ARRAY_COUNT(Fights); ++i)
	{
		if (PC->WasInputKeyJustPressed(Fights[i])) { StartEncounter(i); return; }
	}
	// The levels: in the main menu they only change what the next fight will be.
	bool bNewLevel = false;
	if (PC->WasInputKeyJustPressed(EKeys::G) && !IsStoryFight())
	{
		LevelIndex = (LevelIndex + 1) % FMath::Max(1, Db.Tuning.FightLevels.Num());
		bNewLevel = true;
	}
	const int32 Step = (PC->WasInputKeyJustPressed(EKeys::RightBracket) ? 5 : 0) - (PC->WasInputKeyJustPressed(EKeys::LeftBracket) ? 5 : 0);
	if (Step != 0)
	{
		PartyOffset = FMath::Clamp(PartyOffset + Step, -20, 30);
		bNewLevel = true;
	}
	if (!bInBattle)
	{
		return;
	}
	if (bNewLevel || PC->WasInputKeyJustPressed(EKeys::R)) { StartEncounter(EncounterIndex); return; }
	if (PC->WasInputKeyJustPressed(EKeys::T))   { Battle.bAutoParty = !Battle.bAutoParty; }
	if (PC->WasInputKeyJustPressed(EKeys::F))   { SpeedSetting = SpeedSetting % 3 + 1; }
}

// =============================================================================================
// Menus
// =============================================================================================

FString ABattleGameMode::ArtNameFor(const FCombatant& Unit) const
{
	FString Name = Unit.Def->Id;
	for (int32 i = 0; i <= Unit.Phase && Unit.Def->Phases.IsValidIndex(i); ++i)
	{
		if (Art.Contains(Unit.Def->Phases[i].Art) || OwnPicture(Unit.Def->Phases[i].Art)) { Name = Unit.Def->Phases[i].Art; }
	}
	return Name;
}

UTexture2D* ABattleGameMode::ArtFor(const FCombatant& Unit, float PixelsTall) const
{
	return Sized(ArtNameFor(Unit), PixelsTall);
}

/** The smallest copy of a picture that is still big enough. 0 = the full size. */
UTexture2D* ABattleGameMode::Sized(const FString& Name, float PixelsTall) const
{
	if (UTexture2D* Own = OwnPicture(Name)) { return Own; }
	const TObjectPtr<UTexture2D>* Best = Art.Find(Name);
	for (const TCHAR* Size : { TEXT("@2"), TEXT("@4") })
	{
		const TObjectPtr<UTexture2D>* Smaller = Art.Find(Name + Size);
		if (PixelsTall > 0.f && Smaller && (*Smaller)->GetSizeY() >= PixelsTall) { Best = Smaller; }
	}
	return Best ? Best->Get() : nullptr;
}

TArray<FString> ABattleGameMode::RootOptions() const
{
	TArray<FString> Options = { TEXT("Attack"), TEXT("Skills"), TEXT("Burst"), TEXT("Defend"), TEXT("Pass"), TEXT("Item"), TEXT("Swap"), TEXT("Flee") };
	if (Battle.Units.IsValidIndex(Battle.Current) && Battle.AttuneOptions(Battle.Current).Num() > 0) { Options.Add(TEXT("Attune")); }
	return Options;
}

TArray<FSkillDef> ABattleGameMode::SkillList() const
{
	TArray<FSkillDef> Out;
	if (Battle.Units.IsValidIndex(Battle.Current))
	{
		const FUnitDef& Def = *Battle.Units[Battle.Current].Def;
		for (const TArray<FString>* Ids : { &Def.Skills, &Def.PassiveSkills })
		{
			for (const FString& Id : *Ids)
			{
				if (const FSkillDef* Skill = Db.Skill(Id)) { Out.Add(*Skill); }
			}
		}
		// The three passives that come with levels are rules of their own, not skills in combat.json.
		for (const FString& Id : Def.Passives)
		{
			FSkillDef& Skill = Out.AddDefaulted_GetRef();
			Skill.Id = Id;
			Skill.Kind = ESkillKind::Passive;
			Skill.Target = ETarget::Self;
			Skill.Name = Id == TEXT("head_start") ? TEXT("Head Start") : Id == TEXT("riposte") ? TEXT("Riposte") : TEXT("Second Wind");
			Skill.Desc = Id == TEXT("head_start") ? TEXT("+1 Edge on the first turn of each battle") : Id == TEXT("riposte") ? TEXT("After blocking, draining or repelling an attack, the next turn starts with +1 Edge") : TEXT("+1 Edge on every turn");
		}
	}
	return Out;
}

TArray<int32> ABattleGameMode::SwapList() const
{
	TArray<int32> Out;
	for (int32 i = 0; i < Battle.Units.Num(); ++i)
	{
		if (!Battle.Units[i].bEnemy && Battle.Units[i].bReserve && Battle.Units[i].Alive())
		{
			Out.Add(i);
		}
	}
	return Out;
}

int32 ABattleGameMode::HoveredDelay() const
{
	if (!Battle.bAwaitingInput)
	{
		return -1;
	}
	switch (Menu)
	{
	case EMenu::Root:
	{
		const FString Option = RootOptions()[FMath::Min(RootIndex, RootOptions().Num() - 1)];
		if (Option == TEXT("Defend")) { return Db.Tuning.DefendDelay; }
		if (Option == TEXT("Pass")) { return Db.Tuning.PassDelay; }
		return Option == TEXT("Swap") ? 0 : Db.Tuning.TurnDelay;
	}
	case EMenu::Target:
		return Battle.ActionDelay(Pending);
	default:
		return Db.Tuning.TurnDelay;
	}
}

bool ABattleGameMode::HoveredSkill(FSkillDef& OutSkill, int32& OutTarget) const
{
	OutTarget = INDEX_NONE;
	if (!Battle.bAwaitingInput || !Battle.Units.IsValidIndex(Battle.Current)) { return false; }
	const FSkillDef* Found = nullptr;
	bool bAttack = false;
	if (Menu == EMenu::Root)
	{
		const FString Option = RootOptions()[FMath::Min(RootIndex, RootOptions().Num() - 1)];
		bAttack = Option == TEXT("Attack");
		Found = Option == TEXT("Burst") ? Db.Skill(Battle.Units[Battle.Current].Def->BurstSkill) : nullptr;
	}
	else if (Menu == EMenu::Skills)
	{
		const TArray<FSkillDef> Skills = SkillList();
		if (!Skills.IsValidIndex(ListIndex)) { return false; }
		OutSkill = Skills[ListIndex];
		return true;
	}
	else if (Menu == EMenu::Target)
	{
		bAttack = Pending.Type == EActionType::Attack;
		Found = Pending.Type == EActionType::Skill ? Db.Skill(Pending.SkillId) : nullptr;
		OutTarget = !bTargetAll && TargetOptions.IsValidIndex(TargetCursor) ? TargetOptions[TargetCursor] : INDEX_NONE;
	}
	if (!Found && !bAttack) { return false; }
	OutSkill = Found ? *Found : Battle.BasicAttack(Battle.Current);
	return true;
}

FString ABattleGameMode::HoveredDescription() const
{
	if (!Battle.bAwaitingInput)
	{
		return FString();
	}
	const FCombatant& Unit = Battle.Units[Battle.Current];
	if (Menu == EMenu::Skills)
	{
		const TArray<FSkillDef> Skills = SkillList();
		if (Skills.IsValidIndex(ListIndex))
		{
			FString Why;
			const bool bOk = Battle.CanUseSkill(Battle.Current, Skills[ListIndex], &Why);
			const FString Reach = FBattle::SkillReach(Skills[ListIndex]);
			return (bOk || Skills[ListIndex].Kind == ESkillKind::Passive ? Reach : FString::Printf(TEXT("[%s] %s"), *Why, *Reach)) + (Skills[ListIndex].Desc.IsEmpty() ? TEXT("") : TEXT(". ")) + Skills[ListIndex].Desc;
		}
	}
	if (Menu == EMenu::Items && Db.Items.IsValidIndex(ListIndex))
	{
		const FItemDef& Item = Db.Items[ListIndex];
		const int32 Share = FMath::RoundToInt(100.f * Item.Amount);
		return Item.Effect == TEXT("healpct") ? FString::Printf(TEXT("One ally: heals %d%% of max HP. Costs 1 Edge"), Share)
			: Item.Effect == TEXT("sp") ? (Item.Share > 0.f ? FString::Printf(TEXT("One ally: restores %d%% of max SP, at least %d. Costs 1 Edge"), FMath::RoundToInt(100.f * Item.Share), FMath::RoundToInt(Item.Amount)) : FString::Printf(TEXT("One ally: restores %d SP. Costs 1 Edge"), FMath::RoundToInt(Item.Amount)))
			: Item.Effect == TEXT("revive") ? FString::Printf(TEXT("One fallen ally: gets up with %d%% HP. Costs 1 Edge"), Share)
			: FString(TEXT("One ally: removes all bad statuses. Costs 1 Edge"));
	}
	if (Menu == EMenu::Root)
	{
		const FString Option = RootOptions()[FMath::Min(RootIndex, RootOptions().Num() - 1)];
		if (Option == TEXT("Attack")) { return FString::Printf(TEXT("%s hit, +1 Focus"), Combat::DmgName(Unit.Def->Weapon)); }
		if (Option == TEXT("Burst"))
		{
			const FSkillDef* Burst = Db.Skill(Unit.Def->BurstSkill);
			return Burst ? Burst->Name + TEXT(": ") + Burst->Desc : FString();
		}
		if (Option == TEXT("Defend")) { return TEXT("Ends turn: half damage, +1 Focus. If attacked: +1 flickering Edge next turn"); }
		if (Option == TEXT("Pass"))
		{
			const int32 Ally = Battle.NextAlly(Battle.Current);
			return Battle.CanPass(Battle.Current) ? FString::Printf(TEXT("Ends turn: 1 flickering Edge to %s"), *Battle.Units[Ally].DisplayName) : TEXT("The next ally already holds one");
		}
		if (Option == TEXT("Swap"))   { return TEXT("Free, once per turn: a reserve takes over"); }
		if (Option == TEXT("Attune")) { return TEXT("1 Edge: change what Wren is weak to"); }
		if (Option == TEXT("Flee"))   { return TEXT("Not possible against bosses"); }
	}
	if (Menu == EMenu::Target)
	{
		const bool bAttack = Pending.Type == EActionType::Attack;
		const FSkillDef* Skill = Pending.Type == EActionType::Skill ? Db.Skill(Pending.SkillId) : nullptr;
		if (!bTargetAll && (bAttack || (Skill && Skill->Kind == ESkillKind::Damage)) && TargetOptions.IsValidIndex(TargetCursor))
		{
			return Battle.DescribeAttack(Battle.Current, bAttack ? Battle.BasicAttack(Battle.Current) : *Skill, TargetOptions[TargetCursor]);
		}
		const bool bAllies = Skill && Skill->Kind != ESkillKind::Damage;
		return bTargetAll ? (bAllies ? TEXT("Works on everyone marked. Enter to confirm") : TEXT("Hits all. The WORST result counts!")) : TEXT("Left/Right to pick, Enter to confirm");
	}
	return FString();
}

int32 ABattleGameMode::MenuRows(int32 Size) const
{
	return Menu == EMenu::Attune || Size <= 5 ? FMath::Max(1, Size) : FMath::DivideAndRoundUp(Size, 2);
}

float ABattleGameMode::UnitsPerPixel(const FCombatant& Unit) const
{
	const FString Sheet = TEXT("Anim/") + ArtNameFor(Unit);
	const UTexture2D* Picture = Art.Contains(Sheet) || OwnPicture(Sheet) ? Sized(Sheet, 0.f) : nullptr;
	return ABattleStage::UnitsPerPixel(Picture ? FMath::RoundToInt32(Picture->GetSizeY() / TexelsPerPixel(Sheet) / 6.f) : 228, Unit.Def->bPerson || !Unit.bEnemy, Unit.bEnemy) * Stage().FighterSize;
}

bool ABattleGameMode::IsTall(const FString& Sheet) const
{
	const UTexture2D* Own = OwnPicture(Sheet);
	return Own ? Own->GetSurfaceHeight() > ABattleStage::TallFrame * 6 : Fine.Contains(Sheet);
}

void ABattleGameMode::HandleMenuKeys(const APlayerController* PC)
{
	int32 Size = 1;
	switch (Menu)
	{
	case EMenu::Root:   Size = RootOptions().Num(); break;
	case EMenu::Skills: Size = SkillList().Num(); break;
	case EMenu::Items:  Size = Db.Items.Num(); break;
	case EMenu::Swap:   Size = SwapList().Num(); break;
	case EMenu::Attune: Size = Battle.AttuneOptions(Battle.Current).Num(); break;
	case EMenu::Target: Size = TargetOptions.Num(); break;
	}

	int32& Cursor = Menu == EMenu::Root ? RootIndex : Menu == EMenu::Target ? TargetCursor : ListIndex;
	const int32 PerColumn = MenuRows(Size);
	if (PerColumn < Size)
	{
		// Two columns: Left and Right go to the same line of the other one.
		if (PC->WasInputKeyJustPressed(EKeys::Right) || PC->WasInputKeyJustPressed(EKeys::D)) { Cursor = Cursor < PerColumn ? FMath::Min(Cursor + PerColumn, Size - 1) : Cursor - PerColumn; }
		if (PC->WasInputKeyJustPressed(EKeys::Left) || PC->WasInputKeyJustPressed(EKeys::A))  { Cursor = Cursor >= PerColumn ? Cursor - PerColumn : FMath::Min(Cursor + PerColumn, Size - 1); }
	}
	const EPress Press = ReadMenu(PC, Cursor, Size, Menu == EMenu::Target && PerColumn >= Size);
	if (Press == EPress::Confirm)   { Confirm(); }
	else if (Press == EPress::Back) { Back(); }
}

void ABattleGameMode::Confirm()
{
	const FCombatant& Unit = Battle.Units[Battle.Current];
	if (Menu != EMenu::Target)
	{
		Pending = FActionChoice();   // a new choice starts; in Target the choice is kept
	}
	switch (Menu)
	{
	case EMenu::Root:
	{
		const FString Option = RootOptions()[FMath::Min(RootIndex, RootOptions().Num() - 1)];
		if (Option == TEXT("Attack"))
		{
			Pending.Type = EActionType::Attack;
			BeginTargeting(ETarget::Enemy);
		}
		else if (Option == TEXT("Skills"))
		{
			Menu = EMenu::Skills;
			ListIndex = 0;
		}
		else if (Option == TEXT("Burst"))
		{
			const FSkillDef* Burst = Db.Skill(Unit.Def->BurstSkill);
			if (Burst && Battle.CanUseSkill(Battle.Current, *Burst))
			{
				Pending.Type = EActionType::Skill;
				Pending.SkillId = Burst->Id;
				BeginTargeting(Burst->Target);
			}
		}
		else if (Option == TEXT("Defend"))
		{
			Pending.Type = EActionType::Defend;
			Commit();
		}
		else if (Option == TEXT("Pass"))
		{
			if (Battle.CanPass(Battle.Current))
			{
				Pending.Type = EActionType::Pass;
				Commit();
			}
		}
		else if (Option == TEXT("Item"))
		{
			Menu = EMenu::Items;
			ListIndex = 0;
		}
		else if (Option == TEXT("Swap") && !Battle.bSwapped && SwapList().Num() > 0)
		{
			Menu = EMenu::Swap;
			ListIndex = 0;
		}
		else if (Option == TEXT("Attune"))
		{
			Menu = EMenu::Attune;
			ListIndex = 0;
		}
		else if (Option == TEXT("Flee"))
		{
			Pending.Type = EActionType::Flee;
			Commit();
		}
		break;
	}
	case EMenu::Skills:
	{
		const TArray<FSkillDef> Skills = SkillList();
		if (Skills.IsValidIndex(ListIndex) && Battle.CanUseSkill(Battle.Current, Skills[ListIndex]))
		{
			Pending.Type = EActionType::Skill;
			Pending.SkillId = Skills[ListIndex].Id;
			BeginTargeting(Skills[ListIndex].Target);
		}
		break;
	}
	case EMenu::Items:
		if (Battle.ItemCounts.IsValidIndex(ListIndex) && Battle.ItemCounts[ListIndex] > 0)
		{
			Pending.Type = EActionType::Item;
			Pending.Item = ListIndex;
			BeginTargeting(Db.Items[ListIndex].Effect == TEXT("revive") ? ETarget::FallenAlly : ETarget::Ally);
		}
		break;
	case EMenu::Swap:
	{
		const TArray<int32> Reserves = SwapList();
		if (Reserves.IsValidIndex(ListIndex))
		{
			Pending.Type = EActionType::Swap;
			Pending.SwapWith = Reserves[ListIndex];
			Commit();
		}
		break;
	}
	case EMenu::Attune:
	{
		const TArray<int32> Flames = Battle.AttuneOptions(Battle.Current);
		if (Flames.IsValidIndex(ListIndex))
		{
			Pending.Type = EActionType::Attune;
			Pending.Attune = Flames[ListIndex];
			Commit();
		}
		break;
	}
	case EMenu::Target:
		if (TargetOptions.IsValidIndex(TargetCursor))
		{
			// Keep the action chosen before targeting.
			FActionChoice Chosen = Pending;
			Chosen.Target = TargetOptions[TargetCursor];
			Pending = Chosen;
			Commit();
		}
		return;
	}
}

void ABattleGameMode::Back()
{
	Menu = (Menu == EMenu::Target && Pending.Type == EActionType::Skill && SkillList().ContainsByPredicate([this](const FSkillDef& Skill) { return Skill.Id == Pending.SkillId; }))
		? EMenu::Skills
		: (Menu == EMenu::Target && Pending.Type == EActionType::Item) ? EMenu::Items : EMenu::Root;
}

void ABattleGameMode::BeginTargeting(ETarget Mode)
{
	if (Mode == ETarget::Self)
	{
		Pending.Target = Battle.Current;
		Commit();
		return;
	}
	TargetOptions = Battle.TargetsFor(Battle.Current, Mode);
	bTargetAll = Mode == ETarget::AllEnemies || Mode == ETarget::AllAllies || Mode == ETarget::RandomEnemies;
	if (TargetOptions.Num() == 0)
	{
		return;
	}
	// Group skills show every target highlighted; one confirm hits them all.
	Menu = EMenu::Target;
	TargetCursor = 0;
}

void ABattleGameMode::Commit()
{
	FActionChoice Choice = Pending;
	if (Menu == EMenu::Target && bTargetAll)
	{
		Choice.Target = INDEX_NONE;
	}
	Menu = EMenu::Root;
	bTargetAll = false;
	Battle.Submit(Choice);
	Pause = 0.8f;
}

// =============================================================================================
// Headless simulator: plays many fights with the auto-battle AI on both sides
// =============================================================================================

void ABattleGameMode::RunSimulation(int32 Count, const FString& OnlyEncounter)
{
	// Careful players at the enemies' level and below it, reckless ones at it and above. Levels should help, but not replace playing well.
	int32 OnlyLevel = 0;
	FParse::Value(FCommandLine::Get(), TEXT("SimLevel="), OnlyLevel);
	struct FPlayer { const TCHAR* Name; bool bKnows; int32 Offset; bool bCombos = false; };
	const FPlayer Players[] = { { TEXT("careful"), true, 0 }, { TEXT("combos"), true, 0, true }, { TEXT("careful -5"), true, -5 }, { TEXT("reckless"), false, 0 }, { TEXT("reckless +5"), false, 5 }, { TEXT("reckless +10"), false, 10 } };

	const bool bLog = FParse::Param(FCommandLine::Get(), TEXT("SimLog"));   // saves the log of two fights per line
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Unforgiven simulation: %d fights each. careful = knows every affinity; reckless = guesses and learns by hitting; +5 = party 5 levels above the enemies"), Count));
	Lines.Add(TEXT("fight | player | win% | turns | party KOs | edge won | edge lost | repels | passes | enemy hits/turn | enemy edge won | enemy edge lost | breaks | timeouts | items"));
	for (int32 Level : Db.Tuning.FightLevels)
	for (const FEncounterDef& Encounter : Db.Encounters)
	{
		// Story fights have one level of their own: play them once. -SimEncounter=story plays only those.
		const bool bWanted = OnlyEncounter.IsEmpty() || Encounter.Id == OnlyEncounter || (OnlyEncounter == TEXT("story") && Encounter.bStory);
		if (!bWanted || (Encounter.bStory ? Level != Db.Tuning.FightLevels[0] || OnlyLevel > 0 : OnlyLevel > 0 && Level != OnlyLevel))
		{
			continue;
		}
		for (const FPlayer& Player : Players)
		{
			FCombatDatabase SimDb = Db;
			SimDb.Tuning.bAutoKnowsWeaknesses = Player.bKnows;
			SimDb.Tuning.bAICombos = Player.bCombos;
			int32 Wins = 0, Timeouts = 0;
			FBattleStats Sum;
			// Fights share nothing but read-only data, so they run on several cores. Each has its own seed: same results every time.
			FCriticalSection Lock;
			ParallelFor(Count, [&](int32 Run)
			{
				FBattle Sim;
				Sim.Start(SimDb, Encounter, 1000 + Run, Level, Player.Offset);
				Sim.bAutoParty = true;
				int32 Steps = 0;
				while (Sim.Result == EBattleResult::Ongoing && Steps++ < 3000)
				{
					Sim.Advance();
					Sim.Popups.Reset();
					Sim.Fx.Reset();
				}
				FScopeLock Guard(&Lock);
				if (bLog && Run < 2)
				{
					FFileHelper::SaveStringToFile(FString::Join(Sim.Log, TEXT("\n")), *(FPaths::ProjectSavedDir() / FString::Printf(TEXT("SimLog_L%d_%s_%s_%d.txt"), Encounter.bStory ? Encounter.Level : Level, *Encounter.Id, Player.Name, Run)));
				}
				Wins += Sim.Result == EBattleResult::Victory ? 1 : 0;
				Timeouts += Sim.Result == EBattleResult::Ongoing ? 1 : 0;
				const FBattleStats& St = Sim.Stats;
				Sum.Turns += St.Turns;
				Sum.PartyKOs += St.PartyKOs;
				Sum.Bonus += St.Bonus;
				Sum.Lost += St.Lost;
				Sum.Repels += St.Repels;
				Sum.Passes += St.Passes;
				Sum.EnemyTurns += St.EnemyTurns;
				Sum.EnemyActions += St.EnemyActions;
				Sum.EnemyBonus += St.EnemyBonus;
				Sum.EnemyLost += St.EnemyLost;
				Sum.Breaks += St.Breaks;
				Sum.Items += St.Items;
			});
			const double N = FMath::Max(1, Count);
			Lines.Add(FString::Printf(TEXT("%s | %s | %.0f%% | %.1f | %.2f | %.1f | %.1f | %.2f | %.1f | %.2f | %.1f | %.1f | %.1f | %d | %.1f"),
				*FString::Printf(TEXT("L%d %s"), Encounter.bStory ? Encounter.Level : Level, *Encounter.Id), Player.Name, 100.0 * Wins / N, Sum.Turns / N, Sum.PartyKOs / N, Sum.Bonus / N, Sum.Lost / N, Sum.Repels / N, Sum.Passes / N,
				static_cast<double>(Sum.EnemyActions) / FMath::Max(1, Sum.EnemyTurns), Sum.EnemyBonus / N, Sum.EnemyLost / N, Sum.Breaks / N, Timeouts, Sum.Items / N));
		}
	}
	FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")), *SimFile());
}

/** For screenshots: one skill, stopped at one moment. Nothing happens to anybody. */
void ABattleGameMode::ShowTestSkill()
{
	const FSkillDef* Skill = Db.Skill(TestSkill);
	const FSkillShow* Show = Shows.Find(TestSkill);
	if (!Skill || !Show) { return; }
	LoadSkillSheet(TestSkill);
	int32 Actor = Battle.Current;
	for (int32 i = 0; i < Battle.Units.Num(); ++i)
	{
		const FCombatant& Unit = Battle.Units[i];
		bool bKnows = Unit.bEnemy && Unit.Def->Skills.Contains(TestSkill);
		for (const auto& Phase : Unit.Def->Phases) { bKnows |= Unit.bEnemy && Phase.Skills.Contains(TestSkill); }
		if (bKnows) { Actor = i; break; }
	}
	Motions[Actor].Skill = TestSkill;
	Motions[Actor].bWeapon = true;
	Motions[Actor].Act = TestTime;
	const bool bFoes = Skill->Target == ETarget::Enemy || Skill->Target == ETarget::AllEnemies || Skill->Target == ETarget::RandomEnemies;
	const bool bMany = Skill->Target == ETarget::AllEnemies || Skill->Target == ETarget::AllAllies;
	Effects.Reset();
	for (int32 i = 0; i < Battle.Units.Num(); ++i)
	{
		const FCombatant& Unit = Battle.Units[i];
		if (Unit.bReserve || (Unit.bEnemy != Battle.Units[Actor].bEnemy) != bFoes || (Skill->Target == ETarget::Self && i != Actor)) { continue; }
		FEffect& Effect = Effects.AddDefaulted_GetRef();
		Effect.Fx.Unit = i;
		Effect.Fx.Skill = TestSkill;
		Effect.Fx.Kind = Skill->Kind == ESkillKind::Damage ? EFxKind::Hit : bFoes ? EFxKind::Debuff : EFxKind::Buff;
		Effect.Fx.Type = Skill->Type;
		Effect.Age = TestTime - Show->Hit - (Show->bFly ? FlightSeconds : 0.f);
		Effect.From = Actor;
		if (!bMany) { break; }
	}
}

void ABattleGameMode::UpdateShots(float DeltaSeconds)
{
	if (!bShots)
	{
		return;
	}
	// -ShotTour=boss/menu,patrol/skills=2@isel,boss/target,boss/frame=14: many pictures in one start.
	// After the fight comes what to show, then whose turn it has to be. frame = everybody shows that frame of the sheet, field = no panels, last = the boss in its last form.
	FString Tour;
	if (FParse::Value(FCommandLine::Get(), TEXT("ShotTour="), Tour, false))
	{
		static int32 Stop = -1;
		static bool bReady = false, bTaken = false;
		static float Still = 0.f;
		TArray<FString> Stops;
		Tour.ParseIntoArray(Stops, TEXT(","));
		ShotClock += DeltaSeconds;
		if (Stop < 0 || (bTaken && Still > 0.15f) || ShotClock > 25.f)
		{
			if (++Stop >= Stops.Num()) { bShots = false; GEngine->Exec(GetWorld(), TEXT("quit")); return; }
			const FString Fight = Stops[Stop].Left(Stops[Stop].Find(TEXT("/")));
			StartEncounter(FMath::Max(0, Db.Encounters.IndexOfByPredicate([&Fight](const FEncounterDef& One) { return One.Id == Fight; })));
			Battle.bAutoParty = bReady = bTaken = false;
			TestFrame = -1;
			TestSkill.Reset();
			bFieldOnly = false;
			ShotClock = Still = 0.f;
			return;
		}
		Still += DeltaSeconds;
		if (!TestSkill.IsEmpty()) { ShowTestSkill(); }
		if (bTaken || !Battle.bAwaitingInput) { return; }
		FString What, Who, Number;
		Stops[Stop].Split(TEXT("/"), nullptr, &What);
		What.Split(TEXT("@"), &What, &Who);
		if (!Who.IsEmpty() && Battle.Units[Battle.Current].Def->Id != Who)
		{
			FActionChoice Next;
			const int32 Resting = Battle.Units.IndexOfByPredicate([&Who](const FCombatant& Unit) { return Unit.bReserve && Unit.Def->Id == Who; });
			Next.Type = Resting != INDEX_NONE && !Battle.bSwapped ? EActionType::Swap : EActionType::Defend;   // somebody who rests comes in
			Next.SwapWith = Resting;
			Battle.Submit(Next);
			Pause = 0.f;
			return;
		}
		if (!bReady)
		{
			bReady = true;
			Still = 0.f;
			What.Split(TEXT("="), &What, &Number);
			const int32 Pick = FCString::Atoi(*Number);
			if (What == TEXT("frame")) { TestFrame = Pick; }
			if (What == TEXT("field")) { bFieldOnly = true; }
			if (What == TEXT("act"))   // act=wildfire:700 = that skill, 700 milliseconds after it starts
			{
				FString Moment;
				Number.Split(TEXT(":"), &TestSkill, &Moment);
				TestTime = FCString::Atoi(*Moment) / 1000.f;
				bFieldOnly = true;
			}
			if (What == TEXT("last"))
			{
				for (FCombatant& Unit : Battle.Units) { if (Unit.bEnemy && Unit.Def->Phases.Num() > 0) { Unit.HP = Unit.MaxHP * 2 / 5; Unit.Phase = Number.IsEmpty() ? Unit.Def->Phases.Num() - 1 : FMath::Clamp(Pick, 0, Unit.Def->Phases.Num() - 1); } }   // last=0: the first of its other forms
			}
			if (What == TEXT("skills") || What == TEXT("skilltarget")) { Menu = EMenu::Skills; ListIndex = FMath::Clamp(Pick, 0, FMath::Max(0, SkillList().Num() - 1)); }
			if (What == TEXT("target")) { RootIndex = 0; }
			if (What == TEXT("item")) { Menu = EMenu::Items; }
			if (What == TEXT("burst")) { Battle.Units[Battle.Current].Focus = 3; RootIndex = FMath::Max(0, RootOptions().Find(TEXT("Burst"))); Confirm(); }
			if (What == TEXT("target") || What == TEXT("skilltarget")) { Confirm(); }
		}
		if (Still < 0.8f) { return; }
		FString Name = TEXT("ProtoShots");
		FParse::Value(FCommandLine::Get(), TEXT("ShotFolder="), Name);
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Name);
		IFileManager::Get().MakeDirectory(*Folder, true);
		FString File = Stops[Stop];
		for (const TCHAR* Sign : { TEXT("/"), TEXT("="), TEXT("@"), TEXT(":") }) { File.ReplaceInline(Sign, TEXT("_")); }
		FScreenshotRequest::RequestScreenshot(Folder / FString::Printf(TEXT("%02d_%s.png"), Stop, *File), true, false);
		bTaken = true;
		Still = 0.f;
		return;
	}
	// -ShotHit: play by itself and take the 4 pictures while the first screen shake runs, 4 frames apart.
	if (FParse::Param(FCommandLine::Get(), TEXT("ShotHit")))
	{
		Battle.bAutoParty = true;
		static int32 Frames = 0;
		if (ScreenShake.Strength > 0.f && ScreenShake.Age < ShakeSeconds && Frames++ % 4 == 0 && ShotIndex < 4)
		{
			FString Name = TEXT("ProtoShots");
			FParse::Value(FCommandLine::Get(), TEXT("ShotFolder="), Name);
			const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Name);
			IFileManager::Get().MakeDirectory(*Folder, true);
			FScreenshotRequest::RequestScreenshot(Folder / FString::Printf(TEXT("shot_%d.png"), ShotIndex), true, false);
			const FVector2D Moved = ScreenShake.Offset(9.f) * Db.Tuning.Shake;
			FString Units;
			for (int32 i = 0; i < Shakes.Num(); ++i) { Units += FString::Printf(TEXT(" %s(%.1f, %.1f)"), *Battle.Units[i].DisplayName, UnitShake(i).X, UnitShake(i).Y); }
			UE_LOG(LogTemp, Log, TEXT("Unforgiven: shake %d age %.3f screen (%.1f, %.1f)%s"), ShotIndex, ScreenShake.Age, Moved.X, Moved.Y, *Units);
			++ShotIndex;
		}
		ShotClock += DeltaSeconds;
		if ((ShotIndex >= 4 && ScreenShake.Age > ShakeSeconds) || ShotClock > 60.f) { bShots = false; GEngine->Exec(GetWorld(), TEXT("quit")); }
		return;
	}
	// -ShotAct: play by itself and take 10 pictures: 4 moments of a weapon attack, 4 of a spell, 2 of the big band.
	if (FParse::Param(FCommandLine::Get(), TEXT("ShotAct")))
	{
		static const float Moments[3][4] = { { 0.2f, 0.26f, 0.4f, 0.6f }, { 0.3f, 0.54f, 0.74f, 0.95f }, { 0.25f, 0.7f, 99.f, 99.f } };
		static int32 Done[3] = { 0, 0, 0 };
		static int32 DoneAct = 0;
		Battle.bAutoParty = true;
		ShotClock += DeltaSeconds;
		if (SeenActs != DoneAct && Motions.IsValidIndex(Battle.LastActor))
		{
			const FMotion& Motion = Motions[Battle.LastActor];
			const int32 Kind = CutIn.Age < CutInSeconds && Done[2] < 2 ? 2 : Motion.bWeapon ? 0 : 1;
			const float Now = Kind == 2 ? CutIn.Age : Motion.Act;
			if (Done[Kind] < 4 && Now >= Moments[Kind][Done[Kind]] && Now < Moments[Kind][Done[Kind]] + 0.1f)
			{
				DoneAct = SeenActs;
				FString Name = TEXT("ProtoShots");
				FParse::Value(FCommandLine::Get(), TEXT("ShotFolder="), Name);
				const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Name);
				IFileManager::Get().MakeDirectory(*Folder, true);
				static const TCHAR* Kinds[] = { TEXT("weapon"), TEXT("spell"), TEXT("band") };
				FScreenshotRequest::RequestScreenshot(Folder / FString::Printf(TEXT("%s_%d.png"), Kinds[Kind], Done[Kind]++), true, false);
			}
		}
		if (Battle.Result != EBattleResult::Ongoing) { StartEncounter(EncounterIndex); DoneAct = 0; }
		if ((Done[0] + Done[1] + Done[2] >= 10 && CutIn.Age > CutInSeconds + 0.5f) || ShotClock > 50.f) { bShots = false; GEngine->Exec(GetWorld(), TEXT("quit")); }
		return;
	}
	// -ShotWord=BREAK: play by itself and take one picture (word.png) when that word pops up.
	FString ShotWord;
	if (FParse::Value(FCommandLine::Get(), TEXT("ShotWord="), ShotWord))
	{
		Battle.bAutoParty = true;
		ShotClock += DeltaSeconds;
		if (ShotIndex == 0 && ShotClock > 1.f && Floats.ContainsByPredicate([&ShotWord](const FFloatText& One) { return One.Text.Contains(ShotWord) && One.Age > 0.3f && One.Age < 0.5f; }))
		{
			FString Name = TEXT("ProtoShots");
			FParse::Value(FCommandLine::Get(), TEXT("ShotFolder="), Name);
			const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Name);
			IFileManager::Get().MakeDirectory(*Folder, true);
			FScreenshotRequest::RequestScreenshot(Folder / TEXT("word.png"), true, false);
			++ShotIndex;
			ShotClock = 100.f;
		}
		else if (ShotIndex == 0 && Battle.Result != EBattleResult::Ongoing) { StartEncounter(EncounterIndex); }
		if (ShotClock > (ShotIndex ? 101.f : 40.f)) { bShots = false; GEngine->Exec(GetWorld(), TEXT("quit")); }
		return;
	}
	static const float Times[] = { 2.5f, 6.f, 10.f, 14.f };
	ShotClock += DeltaSeconds;
	// -ShotSkill=glacier: open the target menu for that skill in the first shot, with every affinity known.
	FString ShotSkill;
	if (ShotIndex == 0 && Battle.bAwaitingInput && Menu == EMenu::Root && FParse::Value(FCommandLine::Get(), TEXT("ShotSkill="), ShotSkill) && Db.Skill(ShotSkill))
	{
		for (FCombatant& Unit : Battle.Units)
		{
			for (int32 Type = 0; Type < Combat::NumAffinityTypes; ++Type)
			{
				Unit.Known.Add(static_cast<EDmg>(Type));
			}
		}
		Battle.Flicker = 1;
		Pending = FActionChoice();
		Pending.Type = EActionType::Skill;
		Pending.SkillId = ShotSkill;
		BeginTargeting(Db.Skill(ShotSkill)->Target);
	}
	// -ShotFx: hold still and show every skill effect, one per unit, a new set and a new moment for each shot.
	if (FParse::Param(FCommandLine::Get(), TEXT("ShotFx")))
	{
		static const EDmg Types[] = { EDmg::Slash, EDmg::Pierce, EDmg::Blunt, EDmg::Fire, EDmg::Ice, EDmg::Wind, EDmg::Electric, EDmg::Light, EDmg::Dark, EDmg::Primordial };
		static const EFxKind Kinds[] = { EFxKind::Heal, EFxKind::Buff, EFxKind::Debuff, EFxKind::Guard };
		Effects.Reset();
		static const TCHAR* Words[] = { TEXT("WEAK 482"), TEXT("BLOCK"), TEXT("CRIT WEAK 1288"), TEXT("+350"), TEXT("FLICKER NEXT TURN"), TEXT("96"), TEXT("BREAK!"), TEXT("POISE") };
		static const FLinearColor Inks[] = { FLinearColor(1.f, 0.6f, 0.15f), FLinearColor(0.75f, 0.85f, 1.f), FLinearColor(1.f, 0.9f, 0.2f), FLinearColor(0.4f, 1.f, 0.45f), FLinearColor(0.75f, 0.85f, 1.f), FLinearColor::White, FLinearColor(1.f, 0.35f, 0.35f), FLinearColor(1.f, 0.9f, 0.2f) };
		Floats.Reset();
		for (int32 i = 0; i < Battle.Units.Num() * 2; ++i)
		{
			const int32 Word = (i * 3 + ShotIndex) % 8;
			Floats.Add({ i / 2, Words[Word], Inks[Word], 0.6f, i % 2 });
		}
		for (int32 i = 0; i < Battle.Units.Num(); ++i)
		{
			const int32 Pick = (i + (ShotIndex % 2) * 7) % 14;
			FEffect& Effect = Effects.AddDefaulted_GetRef();
			Effect.Fx.Unit = i;
			Effect.Fx.Kind = Pick < 10 ? EFxKind::Hit : Kinds[Pick - 10];
			Effect.Fx.Type = Pick < 10 ? Types[Pick] : EDmg::None;
			Effect.Age = ShotIndex < 2 ? 0.16f : 0.42f;
			Effect.Seed = i * 77 + 5;
		}
	}
	// -ShotHP=0.3: the boss starts with 30% HP and no helpers, to see its later forms.
	float ShotHP = 0.f;
	if (ShotIndex == 0 && FParse::Value(FCommandLine::Get(), TEXT("ShotHP="), ShotHP))
	{
		for (FCombatant& Unit : Battle.Units) { if (Unit.Def->bBoss) { Unit.HP = FMath::Min(Unit.HP, FMath::RoundToInt(Unit.MaxHP * ShotHP)); } else if (Unit.Def->bBound) { Unit.HP = 0; } }
	}
	// -ShotMenu: show the skill menu in the first shot.
	if (ShotIndex == 0 && Battle.bAwaitingInput && Menu == EMenu::Root && FParse::Param(FCommandLine::Get(), TEXT("ShotMenu")))
	{
		Menu = EMenu::Skills;
		ListIndex = 0;
	}
	// -ShotPick=3: put the cursor on that line of the skill menu.
	int32 ShotPick = 0;
	if (ShotIndex == 0 && Menu == EMenu::Skills && FParse::Value(FCommandLine::Get(), TEXT("ShotPick="), ShotPick)) { ListIndex = FMath::Clamp(ShotPick, 0, FMath::Max(0, SkillList().Num() - 1)); }
	// -ShotAttune: show Wren's Attune menu instead.
	if (ShotIndex == 0 && Battle.bAwaitingInput && Menu == EMenu::Root && FParse::Param(FCommandLine::Get(), TEXT("ShotAttune")))
	{
		if (Battle.AttuneOptions(Battle.Current).Num() > 0)
		{
			Menu = EMenu::Attune;
			ListIndex = 0;
		}
		else
		{
			FActionChoice Defend;
			Defend.Type = EActionType::Defend;
			Battle.Submit(Defend);   // not Wren's turn yet
			Pause = 0.f;
		}
	}
	if (ShotIndex >= 1 && ShotClock > Times[0] + 0.5f && !FParse::Param(FCommandLine::Get(), TEXT("ShotFx")))
	{
		Battle.bAutoParty = true;   // after the first shot (taken at the end of its frame), let auto-play run
	}
	if (ShotIndex < UE_ARRAY_COUNT(Times) && ShotClock >= Times[ShotIndex])
	{
		FString Name = TEXT("ProtoShots");
		FParse::Value(FCommandLine::Get(), TEXT("ShotFolder="), Name);
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Name);
		IFileManager::Get().MakeDirectory(*Folder, true);
		FScreenshotRequest::RequestScreenshot(Folder / FString::Printf(TEXT("shot_%d.png"), ShotIndex), true, false);
		++ShotIndex;
	}
	else if (ShotIndex >= UE_ARRAY_COUNT(Times) && ShotClock > Times[UE_ARRAY_COUNT(Times) - 1] + 1.f)
	{
		bShots = false;
		GEngine->Exec(GetWorld(), TEXT("quit"));
	}
}
