#include "BattleStage.h"

#include "CombatTypes.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"

ABattleStage::ABattleStage()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	// The field is between the turn order (y 74) and the panels (y 528). The portrait box covers x < 250 below y 330.
	PartyOfFour = { FromLayout(505, 420), FromLayout(606, 492), FromLayout(396, 492), FromLayout(298, 420) };
	PartyOfFive = { FromLayout(484, 404), FromLayout(640, 452), FromLayout(388, 492), FromLayout(296, 404), FromLayout(526, 503) };
	Boss = FromLayout(866, 494);
	EnemyGroup = { FromLayout(764, 380), FromLayout(932, 474), FromLayout(750, 507), FromLayout(1060, 503), FromLayout(1160, 470) };
	TwoHelpers = { FromLayout(730, 503), FromLayout(1008, 503) };
	ThreeHelpers = { FromLayout(712, 503), FromLayout(1018, 503), FromLayout(1130, 503) };
}

namespace
{
	/** The spot in the list, or the built-in one if somebody made the list too short. */
	FVector2D Pick(const TArray<FVector>& Spots, const TArray<FVector>& BuiltIn, int32 Slot)
	{
		return ABattleStage::ToLayout(Spots.IsValidIndex(Slot) ? Spots[Slot] : BuiltIn[FMath::Clamp(Slot, 0, BuiltIn.Num() - 1)]);
	}
}

FVector2D ABattleStage::PartySpot(int32 Slot, int32 Count) const
{
	const ABattleStage* Normal = GetDefault<ABattleStage>();
	return Count > 4 ? Pick(PartyOfFive, Normal->PartyOfFive, Slot) : Pick(PartyOfFour, Normal->PartyOfFour, Slot);
}

FVector2D ABattleStage::EnemySpot(int32 Slot, int32 Count) const
{
	return Count == 1 ? ToLayout(Boss) : Pick(EnemyGroup, GetDefault<ABattleStage>()->EnemyGroup, Slot);
}

FVector2D ABattleStage::HelperSpot(int32 Slot, int32 Count) const
{
	const ABattleStage* Normal = GetDefault<ABattleStage>();
	return Count > 2 ? Pick(ThreeHelpers, Normal->ThreeHelpers, Slot) : Pick(TwoHelpers, Normal->TwoHelpers, Slot);
}

TArray<FString> ABattleStage::StageIds() const
{
	TArray<FString> Out;
	FCombatDatabase Db;
	FString Error;
	if (Db.Load(FCombatDatabase::DefaultPath(), Error)) { for (const FEncounterDef& Fight : Db.Encounters) { Out.Add(Fight.Id); } }
	return Out;
}

void ABattleStage::ReloadPreview()
{
#if WITH_EDITOR
	ShownStage.Reset();
	BuildPreview();
#endif
}

// =============================================================================================
// The preview in the editor
// =============================================================================================

#if WITH_EDITOR

void ABattleStage::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();
	const UWorld* World = GetWorld();
	if (World && World->WorldType == EWorldType::Editor && !IsTemplate() && ShownStage != PreviewStage) { BuildPreview(); }
}

void ABattleStage::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	const UWorld* World = GetWorld();
	if (!World || World->WorldType != EWorldType::Editor || IsTemplate()) { return; }
	if (ShownStage != PreviewStage || Event.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ABattleStage, Pictures)) { BuildPreview(); }
	else
	{
		if (Event.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ABattleStage, DragThese)) { StoreDragged(); }
		PlacePreview();
	}
}

void ABattleStage::PostEditUndo()
{
	Super::PostEditUndo();
	if (ShownStage != PreviewStage) { BuildPreview(); }
	else { PlacePreview(); }
}

/** A diamond was moved: write its place into the list it came from. */
void ABattleStage::StoreDragged()
{
	const ABattleStage* Normal = GetDefault<ABattleStage>();
	for (int32 i = 0; i < ShownInfo.Num() && i < DragThese.Num(); ++i)
	{
		const FShown& Info = ShownInfo[i];
		const FVector Spot(DragThese[i].X, 0.0, DragThese[i].Z);   // the picture is flat: nearer or further means nothing
		if (Info.bEnemy && !Info.bHelper && Info.Count == 1) { Boss = Spot; continue; }
		TArray<FVector>& List = !Info.bEnemy ? (Info.Count > 4 ? PartyOfFive : PartyOfFour) : Info.bHelper ? (Info.Count > 2 ? ThreeHelpers : TwoHelpers) : EnemyGroup;
		const TArray<FVector>& BuiltIn = !Info.bEnemy ? (Info.Count > 4 ? Normal->PartyOfFive : Normal->PartyOfFour) : Info.bHelper ? (Info.Count > 2 ? Normal->ThreeHelpers : Normal->TwoHelpers) : Normal->EnemyGroup;
		while (List.Num() <= Info.Slot && List.Num() < BuiltIn.Num()) { List.Add(BuiltIn[List.Num()]); }
		if (List.IsValidIndex(Info.Slot)) { List[Info.Slot] = Spot; }
	}
}

/** A flat picture that faces the viewer. Its size is set in PlacePreview. */
UStaticMeshComponent* ABattleStage::AddPicture(const FString& Name, int32 Layer)
{
	UTexture2D* Texture = nullptr;
	if (const TObjectPtr<UTexture2D>* Own = Pictures.Find(Name)) { Texture = *Own; }
	if (!Texture)
	{
		// "wren" is in ProtoData/Art, "Backgrounds/oilmaw" in ProtoData/Backgrounds.
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("ProtoData") / (Name.Contains(TEXT("/")) ? Name : TEXT("Art/") + Name) + TEXT(".png"));
		FImage Picture;
		if (!FPaths::FileExists(File) || !FImageUtils::LoadImage(*File, Picture)) { return nullptr; }
		Texture = FImageUtils::CreateTexture2DFromImage(Picture);
		if (!Texture) { return nullptr; }
		Texture->Filter = TF_Nearest;
		Texture->UpdateResource();
	}
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent.Widget3DPassThrough_Translucent"));
	if (!Plane || !Material) { return nullptr; }
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
	Part->SetupAttachment(RootComponent);
	Part->SetStaticMesh(Plane);
	UMaterialInstanceDynamic* Look = UMaterialInstanceDynamic::Create(Material, Part);
	Look->SetTextureParameterValue(TEXT("SlateUI"), Texture);
	Part->SetMaterial(0, Look);
	Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Part->SetCastShadow(false);
	Part->SetHiddenInGame(true);
	Part->bIsEditorOnly = true;
	Part->SetTranslucentSortPriority(Layer);
	Part->RegisterComponent();
	return Part;
}

void ABattleStage::BuildPreview()
{
	ShownStage = PreviewStage;   // first: registering the parts must not start this again
	for (UStaticMeshComponent* Part : Shown) { if (Part) { Part->DestroyComponent(); } }
	Shown.Reset();
	ShownInfo.Reset();

	FCombatDatabase Db;
	FString Error;
	if (!Db.Load(FCombatDatabase::DefaultPath(), Error)) { return; }
	const FEncounterDef* Fight = Db.Encounters.FindByPredicate([this](const FEncounterDef& One) { return One.Id == PreviewStage; });
	if (!Fight) { return; }

	Shown.Add(AddPicture(TEXT("Backgrounds/") + Fight->Id, 0));
	auto IsHelper = [&Db](const FString& Id) { const FUnitDef* Unit = Db.Units.Find(Id); return Unit && Unit->bBound; };
	auto Add = [&](const FString& Id, bool bEnemy, int32 Slot, int32 Count)
	{
		UStaticMeshComponent* Part = AddPicture(Id, 1);
		const FUnitDef* Unit = Db.Units.Find(Id);
		FShown Info;
		Info.bEnemy = bEnemy;
		Info.bHelper = bEnemy && IsHelper(Id);
		Info.Slot = Slot;
		Info.Count = Count;
		if (Part)
		{
			UTexture* Texture = nullptr;
			Part->GetMaterial(0)->GetTextureParameterValue(FName(TEXT("SlateUI")), Texture);
			const double Scale = FighterSize * UnitsPerPixel(Texture ? Texture->GetSurfaceHeight() : 228, !bEnemy || (Unit && Unit->bPerson), bEnemy);   // the same sizes as in the game
			Info.Size = Texture ? FVector2D(Texture->GetSurfaceWidth(), Texture->GetSurfaceHeight()) * Scale : FVector2D(100.0, 150.0);
			Info.Under = 10.0 * Scale;
		}
		Shown.Add(Part);
		ShownInfo.Add(Info);
	};
	TArray<FString> Party = Fight->Party;
	Party.Append(Fight->Guests);
	for (int32 i = 0; i < Party.Num(); ++i) { Add(Party[i], false, i, Party.Num()); }
	int32 Helpers = 0, Slots[2] = { 0, 0 };
	for (const FString& Id : Fight->Enemies) { Helpers += IsHelper(Id) ? 1 : 0; }
	for (const FString& Id : Fight->Enemies)
	{
		const bool bHelper = IsHelper(Id);
		Add(Id, true, Slots[bHelper ? 1 : 0]++, bHelper ? Helpers : Fight->Enemies.Num() - Helpers);
	}
	PlacePreview();
}

void ABattleStage::PlacePreview()
{
	// The plane lies flat: turn it so that its picture stands upright and looks at +Y, where the camera is.
	const FQuat Upright = FRotationMatrix::MakeFromXY(FVector(1, 0, 0), FVector(0, 0, -1)).ToQuat();
	auto Put = [&](UStaticMeshComponent* Part, const FVector2D& Middle, const FVector2D& Size, double Nearer)
	{
		FVector Where = FromLayout(Middle.X, Middle.Y);
		Where.Y = Nearer;
		Part->SetRelativeTransform(FTransform(Upright, Where, FVector(Size.X / 100.0, Size.Y / 100.0, 1.0)));
	};
	if (Shown.Num() > 0 && Shown[0]) { Put(Shown[0], FVector2D(640.0, 360.0), FVector2D(1280.0, 720.0), -20.0); }
	DragThese.SetNum(ShownInfo.Num());
	for (int32 i = 0; i < ShownInfo.Num(); ++i)
	{
		UStaticMeshComponent* Part = Shown.IsValidIndex(i + 1) ? Shown[i + 1].Get() : nullptr;
		const FShown& Info = ShownInfo[i];
		const FVector2D Feet = !Info.bEnemy ? PartySpot(Info.Slot, Info.Count) : Info.bHelper ? HelperSpot(Info.Slot, Info.Count) : EnemySpot(Info.Slot, Info.Count);
		DragThese[i] = FromLayout(Feet.X, Feet.Y);
		if (!Part) { continue; }
		Part->SetTranslucentSortPriority(1 + FMath::Max(0, FMath::RoundToInt32(Feet.Y)));   // who stands lower is in front
		Put(Part, FVector2D(Feet.X, Feet.Y + Info.Under - Info.Size.Y * 0.5), Info.Size, 0.0);
	}
}

#endif
