#pragma once

#include "CoreMinimal.h"
#include "Battle.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "Fonts/SlateFontInfo.h"
#include "BattleGameMode.generated.h"

class ABattleStage;
class APlayerController;
class UFont;

/**
 * Runs the game: loads combat.json, shows the main menu, paces turns, reads the keyboard and mouse for menus.
 *
 * Keys: arrows/WASD move, Enter/Space/E confirm, Backspace/Q back, M or Tab in-game menu. The mouse works in every menu.
 *       G enemy level (15 / 45 / 70), [ and ] party level below / above it, T auto-battle, F battle speed, R restart, 1 to 9 pick a fight, F5 reload combat.json.
 * Command line: -SimBattles=200 [-SimEncounter=boss] plays fights headless and writes Saved/SimResults.txt.
 *               -SimLevel=45 plays only that enemy level. -RulesTest checks the rules (Saved/RulesTest.txt). -Level=60 sets the first fight's level.
 *               -ProtoShots saves screenshots to Saved/ProtoShots and quits. -Encounter=boss skips the main menu and starts that fight.
 *               -MenuTest presses real keys through every menu (Saved/MenuTest.txt). -ShotMain saves a picture of the first screen (Saved/ProtoShots/main.png).
 */
UCLASS()
class UNFORGIVEN_API ABattleGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	enum class EMenu : uint8 { Root, Skills, Items, Swap, Attune, Target };
	enum class EScreen : uint8 { MainMenu, Battle };

	struct FFloatText
	{
		int32 Unit = INDEX_NONE;
		FString Text;
		FLinearColor Color;
		float Age = 0.f;
		int32 Row = 0;
	};

	static constexpr float FloatSeconds = 1.9f;   // how long a floating text stays

	/** A skill effect playing over a unit. */
	struct FEffect
	{
		FFx Fx;
		float Age = 0.f;             // below 0: still on its way
		int32 Seed = 0;
		int32 From = INDEX_NONE;     // who cast it: magic flies from there to Fx.Unit
		int32 Act = 0;               // the same number for everything one skill did
	};
	static constexpr float FlightSeconds = 0.24f;   // how long a spell flies

	/** What a fighter's body does now. Seconds since each thing started; a big number = long ago. */
	struct FMotion
	{
		float Act = 10.f, Hurt = 10.f;
		bool bWeapon = true;
		FString Skill;   // which skill is played, see FSkillShow
	};

	/** How one skill looks: ProtoData/skill_anims.json, with its pictures in ProtoData/Fx/skills. */
	struct FSkillShow
	{
		TArray<int32> Frames;     // the pictures of the user, in this order
		TArray<float> Seconds;    // how long each one stays
		float Hit = 0.3f;         // when the blow lands
		float Life = 0.85f;       // how long the effect plays
		FString Move;             // how the user travels: dash, leap, blink ...
		bool bAll = false;        // one big picture over the whole group
		bool bFly = false;        // a spell flies there first
		float Length() const { float Sum = 0.f; for (const float One : Seconds) { Sum += One; } return Sum; }
	};
	TMap<FString, FSkillShow> Shows;
	void LoadSkillSheet(const FString& Id);   // when a skill is used for the first time in a fight

	/** The band across the screen with the big picture and the skill's name. */
	struct FCutIn
	{
		int32 Unit = INDEX_NONE;
		FString Name;
		EDmg Type = EDmg::None;
		float Age = 10.f;
	};
	static constexpr float CutInSeconds = 1.15f;

	/** A shake that dies out. Only for show: the battle rules never read it. */
	struct FShake
	{
		float Strength = 0.f;   // 0 to 1
		float Age = 0.f;
		void Start(float NewStrength);
		FVector2D Offset(float Pixels) const;
	};

	ABattleGameMode();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	// ---- State the HUD draws
	FCombatDatabase Db;
	FBattle Battle;
	FString LoadMessage;
	int32 EncounterIndex = 0;
	int32 SpeedSetting = 1;
	int32 LevelIndex = 1;      // which of tuning.fightLevels the enemies are
	int32 PartyOffset = 0;     // party level minus enemy level

	// ---- Screens around the battle
	EScreen Screen = EScreen::Battle;
	bool bPaused = false;      // the in-game menu is open; the battle waits
	bool bHelp = false;        // the how-to-play page, on top of everything
	int32 StageCursor = 0;     // main menu: the stages, then "How to play" and "Quit"
	int32 ChoiceCursor = 0;    // in-game menu, and the choices after a fight
	float ScreenAge = 10.f;    // seconds since the screen changed
	float CursorAge = 10.f;    // seconds since another stage was picked
	float ResultAge = 0.f;     // seconds since the fight ended
	static constexpr float ResultWait = 0.6f;   // so that a key pressed for the battle doesn't pick something here
	TSet<FString> Cleared;     // ids of the stages you have won, kept in Saved/ClearedStages.txt
	TArray<FString> PauseChoices() const;
	TArray<FString> ResultChoices() const;
	bool IsReady() const { return bLoaded; }
	/** Seconds since the Victory or Defeat window opened, or below 0: after a boss falls it opens later. */
	float ResultWindowAge() const;
	bool HasResult() const { return Screen == EScreen::Battle && Battle.Result != EBattleResult::Ongoing; }

	/** A part of the screen that can be clicked. The HUD fills the list again in every frame; the box is in window pixels. */
	struct FZone { FBox2D Box; int32 Index = 0; };
	mutable TArray<FZone> Zones;
	static constexpr int32 MenuButton = -100;   // the zone that opens the in-game menu

	/** The settings from the map (see BattleStage.h), or the built-in ones if the map has none. */
	const ABattleStage& Stage() const;

	bool IsStoryFight() const { return Db.Encounters.IsValidIndex(EncounterIndex) && Db.Encounters[EncounterIndex].bStory; }
	int32 FightLevel() const { return Db.Tuning.FightLevels[FMath::Clamp(LevelIndex, 0, Db.Tuning.FightLevels.Num() - 1)]; }
	EMenu Menu = EMenu::Root;
	int32 RootIndex = 0;
	int32 ListIndex = 0;
	int32 TargetCursor = 0;
	TArray<int32> TargetOptions;
	bool bTargetAll = false;
	FActionChoice Pending;
	TArray<FFloatText> Floats;
	TArray<FEffect> Effects;
	TArray<FShake> Shakes;     // one per unit
	TArray<FMotion> Motions;   // one per unit
	FCutIn CutIn;
	int32 SpotUnit = INDEX_NONE;   // the party member whose big picture stands at the left
	float SpotIn = 0.f;            // 0 = outside the screen, 1 = in place
	FShake ScreenShake;
	FVector2D UnitShake(int32 Index) const;   // in layout pixels

	/** The picture for a unit now (a boss's phase can have its own), or null if there is no file for it. */
	UTexture2D* ArtFor(const FCombatant& Unit, float PixelsTall = 0.f) const;
	/** Any picture by name: "Bust/wren" (big picture), "Anim/wren" (36 frames, 6 x 6), "Fx/fire" (10 frames in a row). Null if there is no such file. */
	UTexture2D* Picture(const FString& Name, float PixelsTall = 0.f) const { return Sized(Name, PixelsTall); }
	/** Small pictures are pixel art: they are drawn at PixelSize layout units per pixel, with hard edges. */
	bool IsPixelArt(const FString& Name) const;
	/** How many texture pixels one pixel of the artwork has: 2 for files (they are doubled), 3 for portraits, 1 for tall fighters and for your own textures. */
	float TexelsPerPixel(const FString& Name) const { return OwnPicture(Name) || Fine.Contains(Name) ? 1.f : Name.StartsWith(TEXT("Bust/")) ? 3.f : 2.f; }
	TSet<FString> PixelArt;
	TSet<FString> Fine;   // sheets with tall fighters
	bool IsTall(const FString& Sheet) const;
	TMap<FString, FVector2D> UsedSize;   // "thornmother": how many pixels of its picture are painted
	/** The size of one drawn pixel of a fighter, in layout units. */
	float UnitsPerPixel(const FCombatant& Unit) const;
	/** Lines in one column of the menu. Lists with more than 5 lines get two columns. */
	int32 MenuRows(int32 Size) const;
	static constexpr float PixelSize = 4.f / 3.f;   // exactly 2 screen pixels in a 1920 x 1080 window
	/** The same for a portrait. One with fewer rows gets bigger pixels (2, 3, 4... on that screen), so all portraits are about equally high. */
	static float PortraitPixel(float Rows) { return FMath::Max(1.f, FMath::RoundToFloat(688.f / Rows)) / 1.5f; }
	/** Where the face is in a picture: center x, center y and width, as parts of the picture. From ProtoData/faces.json. */
	FVector FaceIn(const FString& Name) const;
	TMap<FString, FVector> Faces;
	FString ArtNameFor(const FCombatant& Unit) const;
	/** A piece of the interface from ProtoData/UI. */
	UTexture2D* UiArt(const TCHAR* Name, float PixelsTall = 0.f) const { return Sized(FString(TEXT("UI/")) + Name, PixelsTall); }
	UPROPERTY() TMap<FString, TObjectPtr<UTexture2D>> Art;
	/** The painting behind this fight: ProtoData/Backgrounds/<fight id>.png */
	UPROPERTY() TObjectPtr<UTexture2D> Backdrop;
	UPROPERTY() TObjectPtr<UFont> TextFont;
	UPROPERTY() TObjectPtr<UFont> BoldFont;

	TArray<FString> RootOptions() const;    // Attune only for Wren
	TArray<FSkillDef> SkillList() const;    // the current unit's skills (no Burst)
	TArray<int32> SwapList() const;         // reserves who can come in
	int32 HoveredDelay() const;             // for the timeline preview
	FString HoveredDescription() const;
	/** The skill or attack under the cursor, and who it is aimed at if that is chosen. */
	bool HoveredSkill(FSkillDef& OutSkill, int32& OutTarget) const;

private:
	void LoadData();
	void LoadArt(const FString& Folder, const FString& Prefix);
	bool LoadPicture(const FString& File, const FString& Name, int32 PixelArtHeight);
	void LoadSheets();   // the animations of the units in this fight
	void LoadFaces();
	void LoadShows();
	void PlayActs();   // starts the animation of the last skill
	void LoadFonts();
	UTexture2D* Sized(const FString& Name, float PixelsTall) const;
	UTexture2D* OwnPicture(const FString& Name) const;   // from the BattleStage actor
	void StartEncounter(int32 Index);
	void ShowBackdrop(int32 Index);
	void ResetShow();   // clears everything that moves, shakes or floats
	void GoToMainMenu();
	void LoadProgress();
	void SaveProgress() const;

	enum class EPress : uint8 { None, Confirm, Back };
	/** Moves the cursor with the keys or the mouse, and says if something was picked. */
	EPress ReadMenu(const APlayerController* PC, int32& Cursor, int32 Size, bool bSideways);
	int32 ZoneUnderMouse() const;
	void SetUpMouse(APlayerController* PC);
	void FindMouse(const APlayerController* PC);
	bool HandleScreens(APlayerController* PC);   // true = the battle has to wait
	void PickPause(const FString& Choice);
	void PickResult(const FString& Choice);
	void RunMenuTest(APlayerController* PC, float DeltaSeconds);

	UPROPERTY() TObjectPtr<ABattleStage> StageActor;
	FVector2D Mouse = FVector2D(-1.0, -1.0);
	TOptional<FVector2D> TestMouse;
	bool bMouseMoved = false;
	bool bMouseReady = false;
	bool bMenuTest = false;
	bool bShotMain = false;
public:
	FString TestSkill;       // screenshots: this skill, stopped at TestTime seconds
	float TestTime = 0.f;
	void ShowTestSkill();
	int32 TestFrame = -1;   // screenshots: every fighter shows this frame
	bool bFieldOnly = false;   // screenshots: no panels
private:
	void HandleGlobalKeys(const APlayerController* PC);
	void HandleMenuKeys(const APlayerController* PC);
	void Confirm();
	void Back();
	void BeginTargeting(ETarget Mode);
	void Commit();
	void RunSimulation(int32 Count, const FString& OnlyEncounter);
	void UpdateShots(float DeltaSeconds);

	float Pause = 0.f;
	struct FWaiting { FPopup Popup; float Wait = 0.f; };
	TArray<FWaiting> Waiting;   // numbers that appear when the blow lands
	int32 SeenActs = 0;
	float HitDelay = 0.f;       // seconds until the blow of the last skill lands
	FString BackdropFor;   // the file Backdrop came from
	bool bLoaded = false;
	bool bShots = false;
	float ShotClock = 0.f;
	int32 ShotIndex = 0;
};

/**
 * Draws the battle: painted background, fighters, turn order, plates, menus, log and floating text.
 * Everything is placed on a 1280 x 720 layout and scaled to the window. Text sizes are in layout pixels.
 */
UCLASS()
class UNFORGIVEN_API ABattleHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

private:
	// ---- Drawing helpers
	void Box(float X, float Y, float W, float H, const FLinearColor& Color);
	void Image(const TCHAR* Name, float X, float Y, float W, float H, const FLinearColor& Tint = FLinearColor::White);
	void Zone(float X, float Y, float W, float H, int32 Index);   // this part can be clicked
	void Button(const FString& Text, float X, float Y, float W, float H, int32 Index, bool bHere);
	void Panel(const TCHAR* Name, float X, float Y, float W, float H, float Corner = 20.f, float SideU = 0.22f, float SideV = 0.25f, const FLinearColor& Tint = FLinearColor::White);
	void Ribbon(const TCHAR* Name, float X, float Y, float W, float H);
	void Bar(float X, float Y, float W, float H, float Fraction, const FLinearColor& Color);
	void Tag(const FString& Text, float X, float Y, const FLinearColor& Color);
	void Say(const FString& Text, float X, float Y, const FLinearColor& Color, float Pixels, float Align = 0.f, bool bBold = false, float Outline = 0.f, float Zoom = 1.f);
	FSlateFontInfo FontOf(float Pixels, bool bBold) const;
	float Wide(const FString& Text, float Pixels, bool bBold = false) const;
	FString Fit(const FString& Text, float MaxWidth, float Pixels, bool bBold = false) const;
	TArray<FString> Wrap(const FString& Text, float MaxWidth, float Pixels, int32 MaxLines, bool bBold = false) const;
	/** A filled shape from its corners, in layout pixels. */
	void Shape(const TArray<FVector2D>& Points, const FLinearColor& Color);
	void Stroke(const FVector2D& From, const FVector2D& To, const FLinearColor& Color, float Width);
	void GroundRing(const FVector2D& Feet, float Radius, const FLinearColor& Color, float Width);
	void Face(const FCombatant& Unit, float X, float Y, float W, float H, bool bDiamond);
	void FaceOf(const FString& Id, float X, float Y, float W, float H, bool bDiamond, float Bright = 1.f);
	float DrawEdge(float X, float Y, int32 SolidCount, int32 FlickerCount, float Size);
	float DrawEdgeFor(int32 Index, float X, float Y, float Size);

	// ---- Facts about the fight
	FVector2D UnitPos(int32 Index) const;
	FVector2D UnitSize(int32 Index) const;
	bool HasHelpers() const;   // a boss with helpers needs a different layout
	bool IsTargeted(int32 Index) const;
	FString StatusLine(const FCombatant& Unit) const;
	FLinearColor HPFor(const FCombatant& Unit) const;

	// ---- Screens around the battle
	void DrawMainMenu();
	void DrawStageArt(const FString& Id, bool bEnemyFace);
	void DrawPause();
	void DrawHelp();
	void Shade(float Alpha);   // darkens the whole window

	// ---- Parts of the screen
	void DrawBackdrop();
	void DrawField();
	void DrawTopBar();
	void DrawEnemyPlates();
	void DrawPartyPanel();
	void DrawActorPanel();
	void DrawMenu();
	void DrawLog();
	bool DrawSkillCard();
	void DrawIllustration();
	void DrawCutIn();
	/** One fighter: a frame of its animation sheet, or its still picture if there is no sheet. */
	void DrawUnit(int32 Index, const FVector2D& Pos, const FVector2D& Size);
	/** One frame of a sheet. Turn is in degrees around the middle. */
	void DrawFrame(UTexture2D* Sheet, int32 Columns, int32 Rows, int32 Frame, float X, float Y, float W, float H, const FLinearColor& Tint = FLinearColor::White, bool bGlow = false, float Turn = 0.f);
	/** A soft oval: full color in the middle, nothing at the edge. bGlow adds light, otherwise it paints over. */
	void Soft(const FVector2D& Center, float RadiusX, float RadiusY, const FLinearColor& Color, bool bGlow);
	void DrawMagicCircle(int32 Index, const FVector2D& Feet);
	int32 FrameFor(int32 Index) const;
	void DrawFloats();
	void DrawResult();
	void DrawEffects();
	void DrawEffect(const ABattleGameMode::FEffect& Effect);

	static constexpr float BottomY = 528.f;   // the row of panels at the bottom; the field is above it
	static constexpr float BottomH = 172.f;
	const ABattleGameMode* GM = nullptr;
	FVector2D Origin = FVector2D::ZeroVector;   // moves everything drawn: Middle plus the screen shake
	FVector2D Middle = FVector2D::ZeroVector;   // keeps the layout centered in a window that is not 16:9
	float S = 1.f;   // pixels per layout unit
};
