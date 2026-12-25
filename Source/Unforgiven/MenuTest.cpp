#include "BattleGameMode.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
	struct FMenuStep
	{
		const TCHAR* What;
		TFunction<void()> Before;       // sets something up
		FKey Key;                       // then this is pressed (an invalid key = nothing)
		TFunction<bool()> Check;        // a moment later this has to be true
		const TCHAR* Shot = nullptr;    // and a picture is taken
	};
}

/**
 * -MenuTest: presses real keys and mouse buttons (through the player controller) and checks what each one did.
 * Writes PASS and FAIL lines to Saved/MenuTest.txt, and pictures of the screens to Saved/MenuTest.
 */
void ABattleGameMode::RunMenuTest(APlayerController* PC, float DeltaSeconds)
{
	static TArray<FMenuStep> Steps;
	static TArray<FString> Lines;
	static int32 At = 0, Phase = 0, Fails = 0;
	static float Clock = 0.f;
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());

	if (Steps.Num() == 0)
	{
		const FKey None;
		const int32 N = Db.Encounters.Num();
		// The mouse goes to a zone, or to an empty corner.
		auto Point = [this](int32 Index)
		{
			return [this, Index]()
			{
				TestMouse = FVector2D(1.0, 1.0);
				for (const FZone& Zone : Zones) { if (Zone.Index == Index) { TestMouse = Zone.Box.GetCenter(); } }
			};
		};
		auto Away = [this]() { TestMouse = FVector2D(1.0, 1.0); };
		auto InMenu = [this]() { return Screen == EScreen::MainMenu && Battle.Units.Num() == 0 && !bPaused && !bHelp; };
		auto Fighting = [this](int32 Index) { return [this, Index]() { return Screen == EScreen::Battle && EncounterIndex == Index && Battle.Units.Num() > 0 && !bPaused && !bHelp && Battle.Result == EBattleResult::Ongoing; }; };
		auto CursorOn = [this](int32 Index) { return [this, Index]() { return Screen == EScreen::MainMenu && StageCursor == Index; }; };
		auto Ends = [this](EBattleResult How) { return [this, How]() { TestMouse = FVector2D(1.0, 1.0); Battle.Result = How; }; };
		// Like a real win: the enemies are down too.
		auto Wins = [this]() { TestMouse = FVector2D(1.0, 1.0); for (FCombatant& Unit : Battle.Units) { if (Unit.bEnemy) { Unit.HP = 0; } } Battle.Result = EBattleResult::Victory; };
		auto MyTurn = [this]() { return Battle.bAwaitingInput && Menu == EMenu::Root; };
		static int32 Frozen = 0, OldActs = 0;
		static int32 OldLevel = 0;

		Steps = {
			{ TEXT("Play opens the main menu"), Away, None, InMenu, TEXT("main_1") },
			{ TEXT("Up from the first line goes to Quit"), Away, EKeys::Up, CursorOn(N + 1) },
			{ TEXT("Down goes back to stage 1"), Away, EKeys::Down, CursorOn(0) },
			{ TEXT("Down picks stage 2"), Away, EKeys::Down, CursorOn(1), TEXT("main_2") },
			{ TEXT("G changes the enemy level, still in the menu"), [this]() { OldLevel = LevelIndex; }, EKeys::G, [this, InMenu]() { return InMenu() && LevelIndex != OldLevel; } },
			{ TEXT("] raises the party level, still in the menu"), Away, EKeys::RightBracket, [this, InMenu]() { return InMenu() && PartyOffset == 5; } },
			{ TEXT("[ lowers it again"), Away, EKeys::LeftBracket, [this, InMenu]() { return InMenu() && PartyOffset == 0; } },
			{ TEXT("Pointing at stage 4 picks it"), Point(3), None, CursorOn(3), TEXT("main_4") },
			{ TEXT("Pointing at stage 7 picks it"), Point(6), None, CursorOn(6), TEXT("main_7") },
			{ TEXT("Pointing at stage 9 picks it"), Point(8), None, CursorOn(8), TEXT("main_9") },
			{ TEXT("Clicking How to play opens it"), Point(N), EKeys::LeftMouseButton, [this]() { return bHelp; }, TEXT("help") },
			{ TEXT("Backspace closes it"), Away, EKeys::BackSpace, InMenu },
			{ TEXT("Clicking stage 5 starts it"), Point(4), EKeys::LeftMouseButton, Fighting(4) },
			{ TEXT("M opens the in-game menu"), Away, EKeys::M, [this]() { return bPaused; } },
			{ TEXT("Restart, picked with Down and Enter: Down"), Away, EKeys::Down, [this]() { return bPaused && ChoiceCursor == 1; }, TEXT("paused") },
			{ TEXT("... and Enter restarts stage 5"), Away, EKeys::Enter, Fighting(4) },
			{ TEXT("M again"), Away, EKeys::M, [this]() { Frozen = Battle.Log.Num(); return bPaused; } },
			{ TEXT("The battle stands still while the menu is open"), [this]() { Pause = 0.f; }, None, [this]() { return bPaused && Battle.Log.Num() == Frozen; } },
			{ TEXT("Clicking Auto-battle switches it on"), Point(2), EKeys::LeftMouseButton, [this]() { return bPaused && Battle.bAutoParty; } },
			{ TEXT("Enter switches it off"), Away, EKeys::Enter, [this]() { return bPaused && !Battle.bAutoParty; } },
			{ TEXT("Clicking Battle speed makes it 2x"), Point(3), EKeys::LeftMouseButton, [this]() { return bPaused && SpeedSetting == 2; } },
			{ TEXT("How to play opens over the in-game menu"), Point(4), EKeys::LeftMouseButton, [this]() { return bPaused && bHelp; } },
			{ TEXT("Enter closes it and the in-game menu is still there"), Away, EKeys::Enter, [this]() { return bPaused && !bHelp; } },
			{ TEXT("Number keys do nothing while the menu is open"), Away, EKeys::One, [this]() { return bPaused && EncounterIndex == 4; } },
			{ TEXT("M closes the menu"), Away, EKeys::M, Fighting(4) },
			{ TEXT("Tab opens it"), Away, EKeys::Tab, [this]() { return bPaused; } },
			{ TEXT("Main menu goes to the main menu, on stage 5"), Point(5), EKeys::LeftMouseButton, [this, InMenu]() { return InMenu() && StageCursor == 4; } },
			{ TEXT("Key 1 starts stage 1 from the main menu"), Away, EKeys::One, Fighting(0) },
			{ TEXT("(waiting for the party's turn)"), [this]() { Battle.bAutoParty = false; }, None, MyTurn },
			{ TEXT("Clicking Skills opens the skill list"), Point(1), EKeys::LeftMouseButton, [this]() { return Menu == EMenu::Skills; }, TEXT("skills") },
			{ TEXT("Right click goes back"), Away, EKeys::RightMouseButton, MyTurn },
			{ TEXT("Clicking Attack asks for a target"), Point(0), EKeys::LeftMouseButton, [this]() { return Menu == EMenu::Target && TargetOptions.Num() == 3; } },
			{ TEXT("Pointing at the third enemy aims at it"), Point(2), None, [this]() { OldActs = Battle.LastAct.Count; return Menu == EMenu::Target && TargetCursor == 2; }, TEXT("target") },
			{ TEXT("Clicking it attacks"), Point(2), EKeys::LeftMouseButton, [this]() { return Battle.LastAct.Count > OldActs; } },
			{ TEXT("Clicking the Menu button opens the in-game menu"), Point(MenuButton), EKeys::LeftMouseButton, [this]() { return bPaused; } },
			{ TEXT("Backspace closes it"), Away, EKeys::BackSpace, Fighting(0) },
			{ TEXT("Winning shows Next stage and saves the progress"), Ends(EBattleResult::Victory), None, [this]() { return HasResult() && ResultWindowAge() >= 0.f && ResultChoices().Num() == 3 && Cleared.Contains(Db.Encounters[0].Id); }, TEXT("won") },
			{ TEXT("Right moves to Fight again"), Away, EKeys::Right, [this]() { return ChoiceCursor == 1; } },
			{ TEXT("Left moves back"), Away, EKeys::Left, [this]() { return ChoiceCursor == 0; } },
			{ TEXT("Enter starts stage 2"), Away, EKeys::Enter, Fighting(1) },
			{ TEXT("Losing shows Try again"), Ends(EBattleResult::Defeat), None, [this]() { return HasResult() && ResultWindowAge() >= 0.f && ResultChoices().Num() == 2 && !Cleared.Contains(Db.Encounters[1].Id); }, TEXT("lost") },
			{ TEXT("Clicking Try again starts stage 2 again"), Point(0), EKeys::LeftMouseButton, Fighting(1) },
			{ TEXT("M opens the menu once more"), Away, EKeys::M, [this]() { return bPaused; } },
			{ TEXT("Main menu again"), Point(5), EKeys::LeftMouseButton, [this, InMenu]() { return InMenu() && StageCursor == 1; }, TEXT("main_cleared") },
			{ TEXT("Key 9 starts the last stage"), Away, EKeys::Nine, Fighting(8) },
			{ TEXT("Beating a boss saves the progress at once, but the window waits"), Wins, None, [this]() { return HasResult() && ResultWindowAge() < 0.f && Cleared.Contains(Db.Encounters[8].Id); }, TEXT("boss_down") },
			{ TEXT("Enter picks nothing while it waits"), Away, EKeys::Enter, [this]() { return HasResult() && ResultWindowAge() < 0.f && EncounterIndex == 8; } },
			{ TEXT("(the window comes 5 to 10 seconds after the boss fell)"), Away, None, [this]() { return HasResult() && ResultWindowAge() >= 0.f && ResultAge >= 5.f && ResultAge <= 10.f; }, TEXT("boss_won") },
			{ TEXT("Winning the last stage offers no next stage"), Away, None, [this]() { return HasResult() && ResultChoices().Num() == 2; } },
			{ TEXT("M goes to the main menu after a fight"), Away, EKeys::M, [this, InMenu]() { return InMenu() && StageCursor == 8; } },
			{ TEXT("F5 reloads the data and stays in the menu"), Away, EKeys::F5, [this, InMenu]() { return InMenu() && IsReady() && StageCursor == 8; } },
			{ TEXT("The progress file has both stages"), [this]() { Cleared.Reset(); LoadProgress(); }, None, [this]() { return Cleared.Num() == 2 && Cleared.Contains(Db.Encounters[0].Id) && Cleared.Contains(Db.Encounters[8].Id); } },
		};
		IFileManager::Get().Delete(*(Folder / TEXT("ClearedTest.txt")), false, true, true);
		LoadProgress();
		IFileManager::Get().MakeDirectory(*(Folder / TEXT("MenuTest")), true);
	}

	Clock += DeltaSeconds;
	if (!Steps.IsValidIndex(At))
	{
		Lines.Add(FString::Printf(TEXT("%d steps, %d failed"), Steps.Num(), Fails));
		FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")), *(Folder / TEXT("MenuTest.txt")));
		bMenuTest = false;
		GEngine->Exec(GetWorld(), TEXT("quit"));
		return;
	}
	const FMenuStep& Step = Steps[At];
	auto Send = [&](EInputEvent Event)
	{
		if (Step.Key.IsValid()) { PC->InputKey(FInputKeyEventArgs(nullptr, IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(), Step.Key, Event, 0)); }
	};
	// One step: set up, wait two moments so the screen is drawn, press, look, take the picture.
	if (Phase == 0 && Clock > 0.15f) { Step.Before(); Phase = 1; Clock = 0.f; }
	else if (Phase == 1 && Clock > 0.15f) { Send(IE_Pressed); Phase = 2; Clock = 0.f; }
	else if (Phase == 2 && Clock > 0.1f) { Send(IE_Released); Phase = 3; Clock = 0.f; }
	else if (Phase == 3)
	{
		const bool bGood = Step.Check();
		const float Patience = 12.f;   // an enemy may act first
		if ((bGood && Clock > 0.1f) || Clock > (FString(Step.What).StartsWith(TEXT("(")) || FString(Step.What).StartsWith(TEXT("Clicking it")) ? Patience : 0.5f))
		{
			Fails += bGood ? 0 : 1;
			Lines.Add(FString::Printf(TEXT("%s  %s"), bGood ? TEXT("PASS") : TEXT("FAIL"), Step.What));
			Phase = Step.Shot ? 4 : 6;
			Clock = 0.f;
		}
	}
	else if (Phase == 4 && Clock > 0.8f) { FScreenshotRequest::RequestScreenshot(Folder / TEXT("MenuTest") / FString(Step.Shot) + TEXT(".png"), true, false); Phase = 5; Clock = 0.f; }
	else if (Phase == 5 && Clock > 0.3f) { Phase = 6; }
	else if (Phase == 6) { ++At; Phase = 0; Clock = 0.f; }
}
