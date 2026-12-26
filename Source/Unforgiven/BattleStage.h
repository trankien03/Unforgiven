#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BattleStage.generated.h"

class UFont;
class UStaticMeshComponent;
class UTexture2D;
struct FCombatDatabase;

/**
 * Everything you can change in the Unreal editor, on one actor in the map Content/Maps/Battle.
 * Click it, then: drag the blue diamonds in the viewport to move the fighters, or change the settings in the Details panel. Press Play to see it.
 * What the editor shows (background and fighters) is only a preview: the game draws the real battle itself.
 *
 * 1 unit in the map = 1 unit of the 1280 x 720 screen layout. X goes right, Z goes up, and the middle of the screen is 0, 0.
 */
UCLASS(hidecategories = (Rendering, Replication, Collision, HLOD, Input, Actor, Cooking, Physics, Networking, DataLayers, LevelInstance, WorldPartition, AssetUserData, Activation))
class UNFORGIVEN_API ABattleStage : public AActor
{
	GENERATED_BODY()

public:
	ABattleStage();

	// ---- What the editor shows
	/** The stage you see in the viewport. It changes nothing in the game. */
	UPROPERTY(EditAnywhere, Category = "1 Preview", meta = (GetOptions = "StageIds"))
	FString PreviewStage = TEXT("oilmaw");
	/** Press this after you change combat.json or a PNG file. */
	UFUNCTION(CallInEditor, Category = "1 Preview")
	void ReloadPreview();

	// ---- Where the fighters stand: the spot under their feet
	/** The blue diamonds in the viewport: the fighters of the previewed stage, party first. Dragging one changes the matching list below. */
	UPROPERTY(EditAnywhere, Transient, EditFixedSize, Category = "2 Fighter spots", meta = (MakeEditWidget))
	TArray<FVector> DragThese;
	UPROPERTY(EditAnywhere, Category = "2 Fighter spots")
	TArray<FVector> PartyOfFour;
	/** Used when a guest such as Grey joins. */
	UPROPERTY(EditAnywhere, Category = "2 Fighter spots")
	TArray<FVector> PartyOfFive;
	/** One enemy alone. */
	UPROPERTY(EditAnywhere, Category = "2 Fighter spots")
	FVector Boss;
	/** Two or more enemies. */
	UPROPERTY(EditAnywhere, Category = "2 Fighter spots")
	TArray<FVector> EnemyGroup;
	/** The helpers of a boss, if there are two (Storm Bells). */
	UPROPERTY(EditAnywhere, Category = "2 Fighter spots")
	TArray<FVector> TwoHelpers;
	/** The helpers of a boss, if there are three (Great Lanterns). */
	UPROPERTY(EditAnywhere, Category = "2 Fighter spots")
	TArray<FVector> ThreeHelpers;

	// ---- Main menu
	/** Off = Play goes straight into a fight. */
	UPROPERTY(EditAnywhere, Category = "3 Main menu")
	bool bStartOnMainMenu = true;
	/** The fight to start with if the main menu is off. */
	UPROPERTY(EditAnywhere, Category = "3 Main menu", meta = (GetOptions = "StageIds", EditCondition = "!bStartOnMainMenu"))
	FString FirstStage = TEXT("patrol");
	/** Empty = the name of the project. */
	UPROPERTY(EditAnywhere, Category = "3 Main menu")
	FString Title;
	UPROPERTY(EditAnywhere, Category = "3 Main menu")
	FString Subtitle = TEXT("Choose a stage");
	UPROPERTY(EditAnywhere, Category = "3 Main menu", meta = (ClampMin = 20, ClampMax = 90))
	float TitleSize = 56.f;

	// ---- Battle screen. Offsets are in layout units: X right, Y down.
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	bool bShowPortrait = true;
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	bool bShowTurnOrder = true;
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	bool bShowBattleLog = true;
	/** How big the fighters are. At 0.75 every pixel of a tall fighter is exactly 1 screen pixel in a 1920 x 1080 window. */
	UPROPERTY(EditAnywhere, Category = "4 Battle screen", meta = (ClampMin = 0.25, ClampMax = 2))
	float FighterSize = 0.75f;
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	FVector2D MovePortrait = FVector2D::ZeroVector;
	UPROPERTY(EditAnywhere, Category = "4 Battle screen", meta = (ClampMin = 0.3, ClampMax = 2))
	float PortraitSize = 1.f;
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	FVector2D MoveTopBar = FVector2D::ZeroVector;
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	FVector2D MoveEnemyPlates = FVector2D::ZeroVector;
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	FVector2D MovePartyCards = FVector2D::ZeroVector;
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	FVector2D MoveActionMenu = FVector2D::ZeroVector;
	/** The battle log and the skill card. */
	UPROPERTY(EditAnywhere, Category = "4 Battle screen")
	FVector2D MoveLog = FVector2D::ZeroVector;
	/** Seconds between a boss's defeat and the Victory window, so you can watch it fall and the party cheer. Other fights show the window at once. */
	UPROPERTY(EditAnywhere, Category = "4 Battle screen", meta = (ClampMin = 0, ClampMax = 10))
	float BossVictoryWait = 6.f;
	/** 1 = normal, 0 = no shaking. */
	UPROPERTY(EditAnywhere, Category = "4 Battle screen", meta = (ClampMin = 0, ClampMax = 3))
	float Shaking = 1.f;

	// ---- Colors
	UPROPERTY(EditAnywhere, Category = "5 Colors")
	FColor Text = FColor(244, 240, 226);
	UPROPERTY(EditAnywhere, Category = "5 Colors")
	FColor QuietText = FColor(170, 176, 200);
	/** Titles and hints. */
	UPROPERTY(EditAnywhere, Category = "5 Colors")
	FColor Gold = FColor(255, 216, 118);
	UPROPERTY(EditAnywhere, Category = "5 Colors")
	FColor Health = FColor(112, 220, 96);
	/** At half health and below. */
	UPROPERTY(EditAnywhere, Category = "5 Colors")
	FColor LowHealth = FColor(244, 170, 52);
	UPROPERTY(EditAnywhere, Category = "5 Colors")
	FColor SkillPoints = FColor(84, 168, 255);
	/** Enemy health, and party health when it is nearly empty. */
	UPROPERTY(EditAnywhere, Category = "5 Colors")
	FColor EnemyHealth = FColor(240, 84, 76);

	// ---- Your own pictures and fonts
	/**
	 * Use a texture from the Content Browser instead of a PNG file. The name on the left says which picture it replaces:
	 * "wren" (standing), "Bust/wren" (big portrait), "Anim/wren" (36 frames, 6 x 6), "Backgrounds/oilmaw", "Fx/fire", "UI/navy".
	 */
	UPROPERTY(EditAnywhere, Category = "6 Pictures and fonts")
	TMap<FString, TObjectPtr<UTexture2D>> Pictures;
	/** Empty = Palatino from Windows. */
	UPROPERTY(EditAnywhere, Category = "6 Pictures and fonts")
	TObjectPtr<UFont> TextFont;
	UPROPERTY(EditAnywhere, Category = "6 Pictures and fonts")
	TObjectPtr<UFont> BoldFont;

	/** A frame with more rows than this holds a tall fighter with small pixels. */
	static constexpr int32 TallFrame = 340;
	/** Layout units per drawn pixel at FighterSize 1, from the height of one frame. Small monsters are drawn a third bigger than the giants. */
	static float UnitsPerPixel(float FrameHigh, bool bPerson, bool bEnemy) { return FrameHigh > TallFrame ? 8.f / 9.f : 4.f / 3.f * (bPerson ? (bEnemy ? 1.5f : 1.f) : FrameHigh <= 300.f ? 4.f / 3.f : 1.f); }
	/** A spot in the 1280 x 720 layout (Y down). If the list is too short, the built-in spots are used. */
	static FVector2D ToLayout(const FVector& Spot) { return FVector2D(Spot.X + 640.0, 360.0 - Spot.Z); }
	static FVector FromLayout(double X, double Y) { return FVector(X - 640.0, 0.0, 360.0 - Y); }
	FVector2D PartySpot(int32 Slot, int32 Count) const;
	FVector2D EnemySpot(int32 Slot, int32 Count) const;
	FVector2D HelperSpot(int32 Slot, int32 Count) const;

#if WITH_EDITOR
	virtual void PostRegisterAllComponents() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	virtual void PostEditUndo() override;
#endif

private:
	UFUNCTION()
	TArray<FString> StageIds() const;

#if WITH_EDITOR
	void BuildPreview();
	void PlacePreview();
	void StoreDragged();
	UStaticMeshComponent* AddPicture(const FString& File, int32 Layer);
#endif

	// Only in the editor, never saved.
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Shown;   // the background, then the fighters
	struct FShown { bool bEnemy = false, bHelper = false; int32 Slot = 0, Count = 0; FVector2D Size = FVector2D::ZeroVector; double Under = 0.0; };
	TArray<FShown> ShownInfo;   // one per fighter
	FString ShownStage;
};
