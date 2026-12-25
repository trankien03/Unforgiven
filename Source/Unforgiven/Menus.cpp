#include "BattleGameMode.h"

#include "BattleStage.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// The screens around the battle: main menu, in-game menu, the choices after a fight, and the mouse. BattleHUD.cpp draws them.

// =============================================================================================
// Settings from the map
// =============================================================================================

const ABattleStage& ABattleGameMode::Stage() const
{
	return StageActor ? *StageActor : *GetDefault<ABattleStage>();
}

UTexture2D* ABattleGameMode::OwnPicture(const FString& Name) const
{
	const TObjectPtr<UTexture2D>* Found = Stage().Pictures.Find(Name);
	return Found ? Found->Get() : nullptr;
}

bool ABattleGameMode::IsPixelArt(const FString& Name) const
{
	const UTexture2D* Own = OwnPicture(Name);
	return Own ? Own->GetSurfaceHeight() <= (Name.StartsWith(TEXT("Anim/")) ? 2100 : 400) : PixelArt.Contains(Name);
}

// =============================================================================================
// Which stages are cleared
// =============================================================================================

namespace
{
	FString ProgressFile(bool bTest)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (bTest ? TEXT("ClearedTest.txt") : TEXT("ClearedStages.txt")));
	}
}

void ABattleGameMode::LoadProgress()
{
	TArray<FString> Lines;
	FFileHelper::LoadFileToStringArray(Lines, *ProgressFile(bMenuTest));
	Cleared.Reset();
	for (const FString& Line : Lines) { if (!Line.TrimStartAndEnd().IsEmpty()) { Cleared.Add(Line.TrimStartAndEnd()); } }
}

void ABattleGameMode::SaveProgress() const
{
	if (bShots) { return; }   // screenshots play by themselves
	FFileHelper::SaveStringToFile(FString::Join(Cleared.Array(), TEXT("\n")), *ProgressFile(bMenuTest));
}

// =============================================================================================
// Mouse and menu keys
// =============================================================================================

/** The pointer stays visible, and the keyboard works right after Play, without a click first. */
void ABattleGameMode::SetUpMouse(APlayerController* PC)
{
	if (bMouseReady) { return; }
	bMouseReady = true;
	PC->SetShowMouseCursor(true);
	FInputModeGameAndUI Mode;
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	Mode.SetHideCursorDuringCapture(false);
	PC->SetInputMode(Mode);
	if (FSlateApplication::IsInitialized()) { FSlateApplication::Get().SetAllUserFocusToGameViewport(); }
}

void ABattleGameMode::FindMouse(const APlayerController* PC)
{
	double X = -1.0, Y = -1.0;
	const bool bInside = TestMouse.IsSet() || PC->GetMousePosition(X, Y);
	const FVector2D Now = TestMouse.IsSet() ? TestMouse.GetValue() : bInside ? FVector2D(X, Y) : FVector2D(-1.0, -1.0);
	bMouseMoved = bInside && Mouse.X >= 0.0 && !Now.Equals(Mouse, 0.5);   // a resting mouse never moves the cursor
	Mouse = Now;
}

int32 ABattleGameMode::ZoneUnderMouse() const
{
	for (int32 i = Zones.Num() - 1; i >= 0; --i)
	{
		if (Zones[i].Box.IsInsideOrOn(Mouse)) { return Zones[i].Index; }   // the last one drawn is on top
	}
	return INDEX_NONE;
}

ABattleGameMode::EPress ABattleGameMode::ReadMenu(const APlayerController* PC, int32& Cursor, int32 Size, bool bSideways)
{
	auto Pressed = [PC](const FKey& A, const FKey& B) { return PC->WasInputKeyJustPressed(A) || PC->WasInputKeyJustPressed(B); };
	Size = FMath::Max(1, Size);
	if (Pressed(EKeys::Up, EKeys::W) || (bSideways && Pressed(EKeys::Left, EKeys::A)))    { Cursor = (Cursor + Size - 1) % Size; }
	if (Pressed(EKeys::Down, EKeys::S) || (bSideways && Pressed(EKeys::Right, EKeys::D))) { Cursor = (Cursor + 1) % Size; }

	const int32 Zone = ZoneUnderMouse();
	const bool bOnLine = Zone >= 0 && Zone < Size;
	if (bMouseMoved && bOnLine) { Cursor = Zone; }
	if (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton) && bOnLine)
	{
		Cursor = Zone;
		return EPress::Confirm;
	}
	if (Pressed(EKeys::Enter, EKeys::SpaceBar) || PC->WasInputKeyJustPressed(EKeys::E)) { return EPress::Confirm; }
	return Pressed(EKeys::BackSpace, EKeys::Q) || PC->WasInputKeyJustPressed(EKeys::RightMouseButton) ? EPress::Back : EPress::None;   // not Esc: Esc stops Play-in-Editor
}

// =============================================================================================
// Screens
// =============================================================================================

void ABattleGameMode::GoToMainMenu()
{
	Screen = EScreen::MainMenu;
	bPaused = bHelp = false;
	StageCursor = FMath::Clamp(EncounterIndex, 0, FMath::Max(0, Db.Encounters.Num() - 1));
	Battle = FBattle();   // auto-battle is off again, too
	ResetShow();
	ScreenAge = CursorAge = 0.f;
	ShowBackdrop(StageCursor);
}

TArray<FString> ABattleGameMode::PauseChoices() const
{
	return { TEXT("Resume"), TEXT("Restart stage"), FString::Printf(TEXT("Auto-battle: %s"), Battle.bAutoParty ? TEXT("on") : TEXT("off")), FString::Printf(TEXT("Battle speed: %dx"), SpeedSetting), TEXT("How to play"), TEXT("Main menu") };
}

float ABattleGameMode::ResultWindowAge() const
{
	const bool bBossFell = Battle.Result == EBattleResult::Victory && Battle.Units.ContainsByPredicate([](const FCombatant& Unit) { return Unit.bEnemy && Unit.Def->bBoss; });
	return ResultAge - (bBossFell ? Stage().BossVictoryWait : 0.f);
}

TArray<FString> ABattleGameMode::ResultChoices() const
{
	if (Battle.Result != EBattleResult::Victory) { return { TEXT("Try again"), TEXT("Main menu") }; }
	if (!Db.Encounters.IsValidIndex(EncounterIndex + 1)) { return { TEXT("Fight again"), TEXT("Main menu") }; }
	return { TEXT("Next stage"), TEXT("Fight again"), TEXT("Main menu") };
}

void ABattleGameMode::PickPause(const FString& Choice)
{
	if (Choice == TEXT("Resume"))                           { bPaused = false; }
	else if (Choice == TEXT("Restart stage"))               { StartEncounter(EncounterIndex); }
	else if (Choice.StartsWith(TEXT("Auto-battle")))        { Battle.bAutoParty = !Battle.bAutoParty; }
	else if (Choice.StartsWith(TEXT("Battle speed")))       { SpeedSetting = SpeedSetting % 3 + 1; }
	else if (Choice == TEXT("How to play"))                 { bHelp = true; }
	else if (Choice == TEXT("Main menu"))                   { GoToMainMenu(); }
}

void ABattleGameMode::PickResult(const FString& Choice)
{
	if (Choice == TEXT("Main menu")) { GoToMainMenu(); }
	else { StartEncounter(EncounterIndex + (Choice == TEXT("Next stage") ? 1 : 0)); }
}

/** Reads the menu that is on top. True = the battle has to wait this frame, so one key press never does two things. */
bool ABattleGameMode::HandleScreens(APlayerController* PC)
{
	if (bHelp)
	{
		int32 Nothing = 0;
		if (ReadMenu(PC, Nothing, 1, false) != EPress::None) { bHelp = false; }
		return true;
	}
	if (Screen == EScreen::MainMenu)
	{
		const int32 Stages = Db.Encounters.Num(), Before = StageCursor;
		const EPress Press = ReadMenu(PC, StageCursor, Stages + 2, false);
		if (StageCursor != Before && StageCursor < Stages)
		{
			CursorAge = 0.f;
			EncounterIndex = StageCursor;
			ShowBackdrop(StageCursor);
		}
		if (Press == EPress::Confirm)
		{
			if (StageCursor < Stages)       { StartEncounter(StageCursor); }
			else if (StageCursor == Stages) { bHelp = true; }
			else                            { UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false); }
		}
		return true;
	}
	if (bPaused)
	{
		const TArray<FString> Choices = PauseChoices();
		const EPress Press = ReadMenu(PC, ChoiceCursor, Choices.Num(), false);
		if (Press == EPress::Confirm && Choices.IsValidIndex(ChoiceCursor)) { PickPause(Choices[ChoiceCursor]); }
		else if (Press == EPress::Back) { bPaused = false; }
		return true;
	}
	return false;
}
