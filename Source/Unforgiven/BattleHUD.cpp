#include "BattleGameMode.h"

#include "BattleStage.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineFontServices.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Fonts/SlateFontInfo.h"
#include "Misc/App.h"

namespace
{
	/** Colors are written the way a paint program shows them. */
	FLinearColor Paint8(uint8 R, uint8 G, uint8 B, float A = 1.f)
	{
		FLinearColor Out = FLinearColor::FromSRGBColor(FColor(R, G, B));
		Out.A = A;
		return Out;
	}

	const FLinearColor White = FLinearColor::White;
	const FLinearColor InkColor = Paint8(10, 10, 22);       // outlines
	// The ones without const can be changed on the BattleStage actor (see UseColors).
	FLinearColor TextColor = Paint8(244, 240, 226);   // on blue and red panels
	FLinearColor DimColor = Paint8(170, 176, 200);
	FLinearColor GoldColor = Paint8(255, 216, 118);
	const FLinearColor RedColor = Paint8(255, 128, 116);
	const FLinearColor VioletColor = Paint8(214, 180, 255);
	const FLinearColor PaperInk = Paint8(58, 36, 20);       // on parchment
	const FLinearColor PaperDim = Paint8(148, 118, 84);
	const FLinearColor PaperRed = Paint8(150, 36, 40);
	FLinearColor HPColor = Paint8(112, 220, 96);
	FLinearColor HPLow = Paint8(244, 170, 52);
	FLinearColor SPColor = Paint8(84, 168, 255);
	FLinearColor FoeColor = Paint8(240, 84, 76);

	void UseColors(const ABattleStage& Stage)
	{
		auto Take = [](const FColor& Color) { return Paint8(Color.R, Color.G, Color.B); };
		TextColor = Take(Stage.Text);
		DimColor = Take(Stage.QuietText);
		GoldColor = Take(Stage.Gold);
		HPColor = Take(Stage.Health);
		HPLow = Take(Stage.LowHealth);
		SPColor = Take(Stage.SkillPoints);
		FoeColor = Take(Stage.EnemyHealth);
	}

	/** "Oilmaw (Emberwick)" -> "Oilmaw" and "Emberwick". */
	void SplitName(const FString& Full, FString& Name, FString& Place)
	{
		if (!Full.Split(TEXT(" ("), &Name, &Place)) { Name = Full; Place.Reset(); }
		Place.RemoveFromEnd(TEXT(")"));
	}

	FLinearColor TypeColor(EDmg Type)
	{
		switch (Type)
		{
		case EDmg::Fire:       return Paint8(255, 110, 30);
		case EDmg::Ice:        return Paint8(130, 220, 255);
		case EDmg::Wind:       return Paint8(120, 236, 140);
		case EDmg::Electric:   return Paint8(255, 226, 60);
		case EDmg::Light:      return Paint8(255, 240, 170);
		case EDmg::Dark:       return Paint8(140, 66, 226);
		case EDmg::Primordial: return Paint8(255, 110, 220);
		default:               return Paint8(206, 212, 226);
		}
	}

	/** The files in ProtoData/Fx. */
	FString FxName(const FFx& Fx)
	{
		switch (Fx.Kind)
		{
		case EFxKind::Heal:   return TEXT("heal");
		case EFxKind::Buff:   return TEXT("buff");
		case EFxKind::Debuff: return TEXT("debuff");
		case EFxKind::Guard:  return TEXT("guard");
		default:              return Fx.Type == EDmg::None ? FString(TEXT("blunt")) : FString(Combat::DmgName(Fx.Type)).ToLower();
		}
	}

	bool IsMagic(EDmg Type) { return Type >= EDmg::Fire && Type <= EDmg::Primordial; }

	float Ease(float T) { return 1.f - FMath::Cube(1.f - FMath::Clamp(T, 0.f, 1.f)); }   // fast, then slow

	/** Where the user of a skill is now: X forward, Y up. Seen goes to 0 when they vanish. */
	FVector2D SkillStep(const ABattleGameMode::FSkillShow& Show, float Time, float Reach, float& Seen)
	{
		const FString& Move = Show.Move;
		const float Total = Show.Length(), All = Time / Total, Before = FMath::Min(1.f, Time / Show.Hit), After = FMath::Clamp((Time - Show.Hit) / FMath::Max(0.1f, Total - Show.Hit), 0.f, 1.f);
		const float Back = 1.f - FMath::SmoothStep(0.4f, 1.f, After), Arc = FMath::Sin(All * PI);
		// Draw back, then go: Pull is how far back, From is when it starts to go.
		auto Go = [&](float Far, float Pull, float From) { return (Before < From ? -Pull * Ease(Before / From) : FMath::Lerp(-Pull, Far, Ease((Before - From) / (1.f - From)))) * Back; };
		if (Move == TEXT("dash"))    { return FVector2D(Go(Reach, 12.f, 0.72f), 0.f); }
		if (Move == TEXT("leap"))    { return FVector2D(Go(Reach, 8.f, 0.35f), 78.f * FMath::Sin(FMath::Clamp((Before - 0.3f) / 0.7f, 0.f, 1.f) * PI)); }
		if (Move == TEXT("heavy"))   { return FVector2D(Go(Reach * 0.7f, 22.f, 0.8f), Time < Show.Hit ? 16.f * FMath::Square(FMath::Sin(Before * PI)) : 0.f); }
		if (Move == TEXT("slide"))   { return FVector2D(Go(Reach * 1.2f, 0.f, 0.15f), 0.f); }
		if (Move == TEXT("through")) { return FVector2D(Go(Reach * 1.9f, 20.f, 0.75f), 0.f); }
		if (Move == TEXT("charge"))  { return FVector2D(Go(Reach * 1.5f, 40.f, 0.6f), 0.f); }
		if (Move == TEXT("blink"))   { Seen = FMath::Clamp(FMath::Min(FMath::Abs(Before - 0.7f) * 6.f, FMath::Abs(After - 0.75f) * 8.f), 0.f, 1.f); return FVector2D(Before < 0.7f || After > 0.75f ? 0.f : Reach * 1.4f, 0.f); }
		if (Move == TEXT("vanish"))  { Seen = 1.f - 0.8f * FMath::Clamp(Arc * 1.5f, 0.f, 1.f); return FVector2D(-14.f * Arc, 0.f); }
		if (Move == TEXT("hop"))     { return FVector2D(0.f, 30.f * FMath::Abs(FMath::Sin(All * 2.f * PI))); }
		if (Move == TEXT("float"))   { return FVector2D(0.f, 34.f * Arc + 3.f * FMath::Sin(Time * 9.f) * Arc); }
		if (Move == TEXT("raise"))   { return FVector2D(8.f * Arc, 18.f * Ease(Before) * Back); }
		if (Move == TEXT("stomp"))   { return FVector2D(10.f * Before * Back, Time < Show.Hit ? 22.f * FMath::Abs(FMath::Sin(Before * 2.f * PI)) : 0.f); }
		if (Move == TEXT("back"))    { return FVector2D(-34.f * Ease(After * 4.f) * Back * (Time < Show.Hit ? 0.f : 1.f), 0.f); }
		if (Move == TEXT("spin"))    { return FVector2D(26.f * FMath::Sin(All * 4.f * PI), 7.f * (1.f - FMath::Cos(All * 4.f * PI))); }
		if (Move == TEXT("circle"))  { return FVector2D(46.f * FMath::Sin(All * 2.f * PI), 14.f * (1.f - FMath::Cos(All * 2.f * PI))); }
		if (Move == TEXT("shake"))   { return FVector2D(3.5f * FMath::Sin(Time * 70.f) * FMath::Min(1.f, Arc * 2.f), 0.f); }
		if (Move == TEXT("sink"))    { return FVector2D(-10.f * Arc, -7.f * Arc); }
		return FVector2D::ZeroVector;   // stay
	}
}

// ---------------------------------------------------------------------------------------------
// Drawing helpers (layout is 1280 x 720, scaled to the window)
// ---------------------------------------------------------------------------------------------

void ABattleHUD::Box(float X, float Y, float W, float H, const FLinearColor& Color)
{
	DrawRect(Color, (X + Origin.X) * S, (Y + Origin.Y) * S, W * S, H * S);
}

void ABattleHUD::Image(const TCHAR* Name, float X, float Y, float W, float H, const FLinearColor& Tint)
{
	if (UTexture2D* Picture = GM->UiArt(Name, H * S))
	{
		DrawTexture(Picture, (X + Origin.X) * S, (Y + Origin.Y) * S, W * S, H * S, 0.f, 0.f, 1.f, 1.f, Tint);
	}
}

void ABattleHUD::Zone(float X, float Y, float W, float H, int32 Index)
{
	const FVector2D From((X + Origin.X) * S, (Y + Origin.Y) * S);
	GM->Zones.Add({ FBox2D(From, From + FVector2D(W, H) * S), Index });
}

void ABattleHUD::Button(const FString& Text, float X, float Y, float W, float H, int32 Index, bool bHere)
{
	Panel(bHere ? TEXT("card_on") : TEXT("card"), X, Y, W, H, 14.f);
	Say(Fit(Text, W - 24.f, 16.f, true), X + W * 0.5f, Y + H * 0.5f - 11.f, bHere ? GoldColor : TextColor, 16.f, 0.5f, true);
	Zone(X, Y, W, H, Index);
}

void ABattleHUD::Shade(float Alpha)
{
	if (Alpha > 0.01f) { Box(-Middle.X, -Middle.Y, 1280.f + 2.f * Middle.X, 720.f + 2.f * Middle.Y, Paint8(6, 6, 18, Alpha)); }
}

/** A frame that keeps its corners when it stretches: the picture is cut in 9, and only the middle parts grow. */
void ABattleHUD::Panel(const TCHAR* Name, float X, float Y, float W, float H, float Corner, float SideU, float SideV, const FLinearColor& Tint)
{
	const UTexture2D* Full = GM->UiArt(Name);
	if (!Full)
	{
		Box(X, Y, W, H, Paint8(24, 32, 66, 0.92f));   // the picture is missing: a plain box still works
		return;
	}
	// Corner = the size a 48-pixel corner of the picture gets on screen.
	UTexture2D* Picture = GM->UiArt(Name, Full->GetSizeY() * Corner * S / 48.f);
	const float CX = SideU * Full->GetSizeX() * Corner / 48.f, CY = SideV * Full->GetSizeY() * Corner / 48.f;
	const float Xs[] = { X, X + CX, X + W - CX, X + W }, Ys[] = { Y, Y + CY, Y + H - CY, Y + H };
	const float Us[] = { 0.f, SideU, 1.f - SideU, 1.f }, Vs[] = { 0.f, SideV, 1.f - SideV, 1.f };
	auto At = [this](float Value, float Shift) { return FMath::RoundToFloat((Value + Shift) * S); };   // whole pixels: no gaps between the parts
	for (int32 i = 0; i < 3; ++i)
	{
		for (int32 j = 0; j < 3; ++j)
		{
			const float L = At(Xs[i], Origin.X), T = At(Ys[j], Origin.Y), R = At(Xs[i + 1], Origin.X), B = At(Ys[j + 1], Origin.Y);
			if (R > L && B > T) { DrawTexture(Picture, L, T, R - L, B - T, Us[i], Vs[j], Us[i + 1] - Us[i], Vs[j + 1] - Vs[j], Tint); }
		}
	}
}

void ABattleHUD::Ribbon(const TCHAR* Name, float X, float Y, float W, float H)
{
	Panel(Name, X, Y, W, H, 48.f * H / 84.f, 0.24f, 0.49f);
}

void ABattleHUD::Bar(float X, float Y, float W, float H, float Fraction, const FLinearColor& Color)
{
	Box(X - 1.5f, Y - 1.5f, W + 3.f, H + 3.f, InkColor);
	Box(X, Y, W, H, Paint8(52, 50, 66));
	Image(TEXT("bar"), X, Y, W * FMath::Clamp(Fraction, 0.f, 1.f), H, Color);
}

FSlateFontInfo ABattleHUD::FontOf(float Pixels, bool bBold) const
{
	// A few sizes only: every size the font is drawn in takes room in the font cache.
	const float Size = FMath::RoundToFloat(Pixels * S * 0.75f * 2.f) * 0.5f;
	return FSlateFontInfo((bBold ? GM->BoldFont : GM->TextFont).Get(), FMath::Max(5.f, Size));
}

float ABattleHUD::Wide(const FString& Text, float Pixels, bool bBold) const
{
	return FEngineFontServices::Get().GetFontMeasure()->Measure(Text, FontOf(Pixels, bBold)).X / S;
}

/** One line of text. Align: 0 left, 0.5 centered on X, 1 right. An outline makes it readable on any background. */
void ABattleHUD::Say(const FString& Text, float X, float Y, const FLinearColor& Color, float Pixels, float Align, bool bBold, float Outline, float Zoom)
{
	if (Text.IsEmpty() || Color.A <= 0.f) { return; }
	const float Left = (X + Origin.X) * S - (Align > 0.f ? Align * Wide(Text, Pixels, bBold) * S * Zoom : 0.f);
	const FVector2D At(Zoom == 1.f ? FMath::RoundToFloat(Left) : Left, Zoom == 1.f ? FMath::RoundToFloat((Y + Origin.Y) * S) : (Y + Origin.Y) * S);
	const FSlateFontInfo Font = FontOf(Pixels, bBold);
	auto Put = [&](const FLinearColor& Tint, const FVector2D& Shift)
	{
		FCanvasTextItem Item(At + Shift, FText::FromString(Text), Font, Tint);
		Item.Scale = FVector2D(Zoom, Zoom);
		Canvas->DrawItem(Item);
	};
	FLinearColor Edge = InkColor;
	Edge.A = Color.A * Color.A;   // the copies add up, so they have to fade faster than the text
	if (Outline > 0.f)
	{
		// Dark copies in a circle around the text, and a few lower ones as a shadow.
		const int32 Copies = Outline > 2.5f ? 16 : 8;
		for (int32 i = 0; i < Copies; ++i)
		{
			const float A = 2.f * PI * i / Copies;
			Put(Edge, FVector2D(FMath::Cos(A), FMath::Sin(A) + (FMath::Sin(A) > 0.5f ? 0.45f : 0.f)) * Outline * S);
		}
	}
	else if (Color.GetLuminance() > 0.27f)
	{
		Edge.A *= 0.7f;
		Put(Edge, FVector2D(FMath::Max(1.f, S), FMath::Max(1.f, S)));
	}
	Put(Color, FVector2D::ZeroVector);
}

FString ABattleHUD::Fit(const FString& Text, float MaxWidth, float Pixels, bool bBold) const
{
	if (Wide(Text, Pixels, bBold) <= MaxWidth) { return Text; }
	FString Out = Text;
	while (Out.Len() > 1 && Wide(Out + TEXT("..."), Pixels, bBold) > MaxWidth) { Out.LeftChopInline(1); }
	return Out.TrimEnd() + TEXT("...");
}

TArray<FString> ABattleHUD::Wrap(const FString& Text, float MaxWidth, float Pixels, int32 MaxLines, bool bBold) const
{
	TArray<FString> Words, Lines;
	Text.ParseIntoArray(Words, TEXT(" "));
	for (const FString& Word : Words)
	{
		if (Lines.Num() > 0 && (Lines.Num() == MaxLines || Wide(Lines.Last() + TEXT(" ") + Word, Pixels, bBold) <= MaxWidth)) { Lines.Last() += TEXT(" ") + Word; }
		else { Lines.Add(Word); }
	}
	if (Lines.Num() > 0) { Lines.Last() = Fit(Lines.Last(), MaxWidth, Pixels, bBold); }
	return Lines;
}

/** Edge gems: solid = gold, flickering = red and flashing, with a pale rim that never goes away. */
float ABattleHUD::DrawEdge(float X, float Y, int32 SolidCount, int32 FlickerCount, float Size)
{
	const bool bFlash = FMath::Frac(GetWorld()->GetRealTimeSeconds() * 1.5f) < 0.6f;
	const float Step = Size * 0.82f;
	for (int32 i = 0; i < SolidCount + FlickerCount; ++i)
	{
		Image(i < SolidCount ? TEXT("edge_on") : bFlash ? TEXT("edge_flash") : TEXT("edge_hollow"), X + i * Step, Y, Size, Size);
	}
	return (SolidCount + FlickerCount) * Step;
}

float ABattleHUD::DrawEdgeFor(int32 Index, float X, float Y, float Size)
{
	const FBattle& Battle = GM->Battle;
	const bool bActing = Index == Battle.Current && Battle.Solid + Battle.Flicker > 0;
	return DrawEdge(X, Y, bActing ? Battle.Solid : Battle.EdgeFor(Index), bActing ? Battle.Flicker : (Battle.Units[Index].bPassed ? 1 : 0) + Battle.Units[Index].NextFlicker, Size);
}

/** The face of a unit, cut out of its picture: as a square, or as a diamond for the turn order. */
void ABattleHUD::Face(const FCombatant& Unit, float X, float Y, float W, float H, bool bDiamond)
{
	FaceOf(GM->ArtNameFor(Unit), X, Y, W, H, bDiamond, Unit.Alive() ? 1.f : 0.25f);
}

void ABattleHUD::FaceOf(const FString& Id, float X, float Y, float W, float H, bool bDiamond, float Bright)
{
	// People have a big picture with a detailed face; monsters use their battle picture.
	const FString Bust = TEXT("Bust/") + Id, Name = GM->Picture(Bust) ? Bust : Id;
	const UTexture2D* Full = GM->Picture(Name);
	if (!Full) { return; }
	const FVector Where = GM->FaceIn(Name);
	const float Aspect = static_cast<float>(Full->GetSizeX()) / Full->GetSizeY();
	const float UW = Where.Z, VH = UW * Aspect * H / W;
	const float U = FMath::Clamp(Where.X - UW * 0.5f, 0.f, 1.f - UW), V = FMath::Clamp(Where.Y - VH * 0.5f, 0.f, FMath::Max(0.f, 1.f - VH));
	UTexture2D* Picture = GM->Picture(Name, H * S / VH);
	const FLinearColor Tint(Bright, Bright, Bright);
	const float L = (X + Origin.X) * S, T = (Y + Origin.Y) * S, PW = W * S, PH = H * S;
	if (!bDiamond)
	{
		DrawTexture(Picture, L, T, PW, PH, U, V, UW, VH, Tint);
		return;
	}
	const FVector2D P[] = { FVector2D(L + PW * 0.5f, T), FVector2D(L + PW, T + PH * 0.5f), FVector2D(L + PW * 0.5f, T + PH), FVector2D(L, T + PH * 0.5f) };
	const FVector2D Q[] = { FVector2D(U + UW * 0.5f, V), FVector2D(U + UW, V + VH * 0.5f), FVector2D(U + UW * 0.5f, V + VH), FVector2D(U, V + VH * 0.5f) };
	for (int32 i = 0; i < 2; ++i)
	{
		FCanvasTriangleItem Item(P[0], P[i + 1], P[i + 2], Q[0], Q[i + 1], Q[i + 2], Picture->GetResource());
		Item.SetColor(Tint);
		Item.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Item);
	}
}

FString ABattleHUD::StatusLine(const FCombatant& Unit) const
{
	FString Line;
	for (const TPair<EStatus, FStatusState>& Pair : Unit.Statuses)
	{
		if (Pair.Key == EStatus::Defending) { continue; }
		Line += Combat::StatusShort(Pair.Key);
		if (Pair.Value.Stacks > 1) { Line += FString::Printf(TEXT("x%d"), Pair.Value.Stacks); }
		Line += TEXT("  ");
	}
	if (Unit.Has(EStatus::Defending)) { Line += TEXT("DEF"); }
	return Line.TrimEnd();
}

void ABattleHUD::Shape(const TArray<FVector2D>& Points, const FLinearColor& Color)
{
	auto At = [this](const FVector2D& P) { return FVector2D((P.X + Origin.X) * S, (P.Y + Origin.Y) * S); };
	for (int32 i = 2; i < Points.Num(); ++i)
	{
		FCanvasTriangleItem Item(At(Points[0]), At(Points[i - 1]), At(Points[i]), GWhiteTexture);
		Item.SetColor(Color);
		Item.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Item);
	}
}

void ABattleHUD::Stroke(const FVector2D& From, const FVector2D& To, const FLinearColor& Color, float Width)
{
	const FVector2D Side = FVector2D(-(To - From).Y, (To - From).X).GetSafeNormal() * Width * 0.5f;
	Shape({ From + Side, To + Side, To - Side, From - Side }, Color);
}

/** A flat ring on the ground under a unit. */
void ABattleHUD::GroundRing(const FVector2D& Feet, float Radius, const FLinearColor& Color, float Width)
{
	constexpr int32 Parts = 28;
	auto At = [&](int32 i) { const float A = 2.f * PI * i / Parts; return Feet + FVector2D(FMath::Cos(A) * Radius, FMath::Sin(A) * Radius * 0.26f); };
	FLinearColor Fill = Color;
	Fill.A *= 0.22f;
	for (int32 i = 0; i < Parts; ++i)
	{
		Shape({ Feet, At(i), At(i + 1) }, Fill);
		Stroke(At(i), At(i + 1), Color, Width);
	}
}

// ---------------------------------------------------------------------------------------------
// Where the fighters stand
// ---------------------------------------------------------------------------------------------

bool ABattleHUD::HasHelpers() const
{
	return GM->Battle.Units.ContainsByPredicate([](const FCombatant& Unit) { return Unit.Def->bBound; });
}

/** The top left corner of a unit's box. The spots below are where the feet go. */
FVector2D ABattleHUD::UnitPos(int32 Index) const
{
	const TArray<FCombatant>& Units = GM->Battle.Units;
	const FCombatant& Unit = Units[Index];
	int32 Slot = 0, Count = 0;
	for (int32 i = 0; i < Units.Num(); ++i)
	{
		const bool bCounts = Units[i].bEnemy == Unit.bEnemy && (Unit.bEnemy ? Units[i].Def->bBound == Unit.Def->bBound : !Units[i].bReserve);
		Count += bCounts ? 1 : 0;
		Slot += bCounts && i < Index ? 1 : 0;
	}
	FVector2D Feet;
	if (!Unit.bEnemy)
	{
		Feet = GM->Stage().PartySpot(Slot, Count);   // the spots are on the BattleStage actor in the map
	}
	else if (Unit.Def->bBound)
	{
		Feet = GM->Stage().HelperSpot(Slot, Count);
	}
	else
	{
		Feet = GM->Stage().EnemySpot(Slot, Count);
	}
	const FVector2D Size = UnitSize(Index);
	return Feet - FVector2D(Size.X * 0.5f, Size.Y);
}

FVector2D ABattleHUD::UnitSize(int32 Index) const
{
	const FCombatant& Unit = GM->Battle.Units[Index];
	const FString Name = GM->ArtNameFor(Unit), SheetName = TEXT("Anim/") + Name;
	const float Scale = GM->UnitsPerPixel(Unit), Usual = GM->Stage().FighterSize / 0.75f;
	if (!Unit.bEnemy || Unit.Def->bPerson)
	{
		const float Tall = GM->IsTall(SheetName) ? (Unit.bEnemy ? 232.f : 188.f) : Unit.bEnemy ? 230.f : 150.f;
		return FVector2D(Tall * (GM->IsTall(SheetName) ? 0.42f : 0.55f), Tall) * Usual;
	}
	// A monster is as big as what is drawn in its picture.
	const FVector2D* Used = GM->UsedSize.Find(Name);
	return Used ? FVector2D(FMath::Clamp(Used->X * 0.85f * Scale, 90.f, 330.f), Used->Y * Scale) : FVector2D(150.f, 180.f);
}

bool ABattleHUD::IsTargeted(int32 Index) const
{
	return GM->Battle.bAwaitingInput && GM->Menu == ABattleGameMode::EMenu::Target
		&& (GM->bTargetAll ? GM->TargetOptions.Contains(Index) : GM->TargetOptions.IsValidIndex(GM->TargetCursor) && GM->TargetOptions[GM->TargetCursor] == Index);
}

// ---------------------------------------------------------------------------------------------
// Screen
// ---------------------------------------------------------------------------------------------

void ABattleHUD::DrawHUD()
{
	Super::DrawHUD();
	GM = Cast<ABattleGameMode>(GetWorld()->GetAuthGameMode());
	if (!GM || !Canvas)
	{
		return;
	}
	// The layout always fits the window and sits in the middle; the painting fills what is left.
	S = FMath::Max(0.1f, FMath::Min(Canvas->ClipX / 1280.f, Canvas->ClipY / 720.f));
	Middle = FVector2D(Canvas->ClipX / S - 1280.f, Canvas->ClipY / S - 720.f) * 0.5f;
	Origin = Middle;
	Box(-Middle.X, -Middle.Y, 1280.f + 2.f * Middle.X, 720.f + 2.f * Middle.Y, Paint8(16, 18, 36));

	UseColors(GM->Stage());
	GM->Zones.Reset();
	if (GM->IsReady() && GM->Screen == ABattleGameMode::EScreen::MainMenu)
	{
		DrawBackdrop();
		DrawMainMenu();
		if (GM->bHelp) { DrawHelp(); }
		Shade(1.f - Ease(GM->ScreenAge / 0.35f));
		return;
	}
	if (GM->Battle.Units.Num() == 0)
	{
		const TArray<FString> Why = Wrap(GM->LoadMessage, 1200.f, 15.f, 12);
		for (int32 i = 0; i < Why.Num(); ++i) { Say(Why[i], 40.f, 80.f + i * 20.f, RedColor, 15.f); }
		Say(TEXT("Fix Content/ProtoData/combat.json, then press F5."), 40.f, 40.f, TextColor, 18.f, 0.f, true);
		return;
	}
	const ABattleStage& Stage = GM->Stage();
	const FVector2D Shake = GM->ScreenShake.Offset(9.f) * GM->Db.Tuning.Shake * Stage.Shaking;
	Origin = Middle + Shake;
	DrawBackdrop();
	DrawField();
	if (GM->bFieldOnly) { return; }
	const FVector2D Panels = Middle + Shake * 0.4f;   // the panels shake less, so you can keep reading
	Origin = Panels + Stage.MoveTopBar;
	DrawTopBar();
	Origin = Panels + Stage.MoveEnemyPlates;
	DrawEnemyPlates();
	// The bottom row: menu, party and log. While you choose a skill: menu, that character and the skill.
	Origin = Panels + Stage.MoveLog;
	const bool bSkill = DrawSkillCard();
	if (!bSkill) { DrawLog(); }
	Origin = Panels + Stage.MovePartyCards;
	if (bSkill) { DrawActorPanel(); }
	else { DrawPartyPanel(); }
	Origin = Panels + Stage.MoveActionMenu;
	if (Stage.bShowPortrait) { DrawIllustration(); }
	Origin = Panels;
	DrawMenu();
	Origin = Middle + Shake;
	DrawFloats();
	Origin = Middle;
	DrawCutIn();
	DrawResult();
	if (GM->bPaused) { DrawPause(); }
	if (GM->bHelp) { DrawHelp(); }
	Shade(1.f - Ease(GM->ScreenAge / 0.35f));   // a short fade when the screen changes
}

void ABattleHUD::DrawBackdrop()
{
	// The painting is a little bigger than the window, so a screen shake never shows its edge.
	if (GM->Backdrop)
	{
		const float Cover = FMath::Max(1.f + Middle.X / 640.f, 1.f + Middle.Y / 360.f) * 1.02f;
		DrawTexture(GM->Backdrop, (Origin.X + 640.f - 640.f * Cover) * S, (Origin.Y + 360.f - 360.f * Cover) * S, 1280.f * Cover * S, 720.f * Cover * S, 0.f, 0.f, 1.f, 1.f);
		return;
	}
	for (int32 i = 0; i < 12; ++i) { Box(-12.f, i * 18.f, 1304.f, 18.5f, FMath::Lerp(Paint8(26, 30, 60), Paint8(120, 104, 120), i / 11.f)); }
	Box(-12.f, 216.f, 1304.f, 520.f, Paint8(60, 58, 76));
}

void ABattleHUD::DrawTopBar()
{
	const FBattle& Battle = GM->Battle;
	const int32 Gap = Battle.PartyLevel - Battle.EnemyLevel;
	Panel(TEXT("navy"), 8.f, 6.f, 286.f, 62.f, 20.f);
	Say(Fit(Battle.EncounterName, 258.f, 17.f, true), 22.f, 13.f, GoldColor, 17.f, 0.f, true);
	Say(FString::Printf(TEXT("Enemy Lv %d"), Battle.EnemyLevel), 22.f, 38.f, TextColor, 13.f);
	Say(FString::Printf(TEXT("Party Lv %d (%s%d)"), Battle.PartyLevel, Gap >= 0 ? TEXT("+") : TEXT(""), Gap), 120.f, 38.f, Gap > 0 ? HPColor : Gap < 0 ? RedColor : TextColor, 13.f);

	// Turn order: a gold thread with a portrait for each turn.
	if (!GM->Stage().bShowTurnOrder) { return; }
	const TArray<int32> Order = Battle.PredictTimeline(10, GM->HoveredDelay());
	int32 PreviewSlot = INDEX_NONE;
	for (int32 k = 1; k < Order.Num() && PreviewSlot == INDEX_NONE; ++k)
	{
		PreviewSlot = Order[k] == Battle.Current ? k : INDEX_NONE;
	}
	Box(306.f, 28.f, 966.f, 5.f, InkColor);
	Box(306.f, 29.5f, 966.f, 2.f, Paint8(222, 176, 92));
	for (int32 k = Order.Num() - 1; k >= 0; --k)
	{
		const FCombatant& Unit = Battle.Units[Order[k]];
		const bool bNow = k == 0, bNext = k == PreviewSlot && Battle.bAwaitingInput;
		const float X = 346.f + k * 97.f, Y = 30.f, R = bNow ? 30.f : 25.f;
		Image(Unit.bEnemy ? TEXT("medal_red") : TEXT("medal_blue"), X - R, Y - R, R * 2.f, R * 2.f);
		Face(Unit, X - R + 4.f, Y - R + 4.f, R * 2.f - 8.f, R * 2.f - 8.f, true);
		Image(bNow ? TEXT("rim") : Unit.bEnemy ? TEXT("rim_red") : TEXT("rim_blue"), X - R, Y - R, R * 2.f, R * 2.f, bNext ? White : bNow ? White : FLinearColor(0.75f, 0.75f, 0.75f));
		const FString Name = bNext ? FString(TEXT("you, next")) : Unit.DisplayName;
		Say(Fit(Name, 94.f, 12.f, true), X, 56.f, bNow || bNext ? GoldColor : TextColor, 12.f, 0.5f, true, 2.f);
	}
}

void ABattleHUD::DrawField()
{
	const FBattle& Battle = GM->Battle;
	// Who stands further back is drawn first.
	TArray<int32> Order;
	for (int32 i = 0; i < Battle.Units.Num(); ++i)
	{
		if (Battle.Units[i].bEnemy || !Battle.Units[i].bReserve) { Order.Add(i); }
	}
	Order.Sort([this](int32 A, int32 B) { return UnitPos(A).Y + UnitSize(A).Y < UnitPos(B).Y + UnitSize(B).Y; });

	for (int32 i : Order)
	{
		const FCombatant& Unit = Battle.Units[i];
		const FVector2D Rest = UnitPos(i), Size = UnitSize(i);
		const FVector2D Pos = Rest + GM->UnitShake(i);   // the body shakes, the text next to it stays readable
		const FVector2D Feet = Rest + FVector2D(Size.X * 0.5f, Size.Y - 5.f);
		const bool bActing = i == Battle.Current && Battle.Result == EBattleResult::Ongoing;
		const float Radius = Size.X * (Unit.Def->bBoss ? 0.52f : 0.6f);
		if (IsTargeted(i))  { GroundRing(Feet, Radius + 5.f, Paint8(255, 96, 84, 0.95f), 3.f); }
		else if (bActing)   { GroundRing(Feet, Radius, Paint8(255, 214, 104, 0.9f), 2.5f); }

		DrawUnit(i, Pos, Size);
		if (Battle.bAwaitingInput && !Battle.bAutoParty && GM->Menu == ABattleGameMode::EMenu::Target && GM->TargetOptions.Contains(i))
		{
			Zone(Rest.X, Rest.Y, Size.X, Size.Y + 24.f, GM->bTargetAll ? 0 : GM->TargetOptions.IndexOfByKey(i));   // click a fighter to aim at it
		}
	}
	DrawEffects();

	// Names and marks last, so nobody stands in front of them.
	if (GM->IsStoryFight())
	{
		const FString& Tip = GM->Db.Encounters[GM->EncounterIndex].Intro;
		const float W = Wide(Tip, 14.f, true) + 150.f;
		Image(TEXT("plate"), 600.f - W * 0.5f, 77.f, W, 24.f);
		Say(Tip, 600.f, 80.f, GoldColor, 14.f, 0.5f, true);
	}
	for (int32 i : Order)
	{
		const FCombatant& Unit = Battle.Units[i];
		const FVector2D Pos = UnitPos(i), Size = UnitSize(i);
		const FVector2D Feet = Pos + FVector2D(Size.X * 0.5f, Size.Y - 5.f);
		const bool bActing = i == Battle.Current && Battle.Result == EBattleResult::Ongoing;
		if (Unit.bEnemy && !Unit.Alive()) { continue; }
		if (!Unit.Def->bBoss)
		{
			const float X = Feet.X, Y = Feet.Y + 4.f, W = Unit.bEnemy ? 74.f : 66.f;
			Say(Unit.DisplayName, X, Y, Unit.Alive() ? TextColor : DimColor, 12.5f, 0.5f, true, 2.f);
			if (!Unit.bEnemy) { Bar(X - W * 0.5f, Y + 18.f, W, 4.f, static_cast<float>(Unit.HP) / Unit.MaxHP, HPFor(Unit)); }
		}
		if (Unit.bBroken)                   { Tag(TEXT("BROKEN"), Feet.X, Pos.Y + Size.Y * 0.55f, RedColor); }
		else if (Unit.Has(EStatus::Poise))  { Tag(TEXT("POISE"), Feet.X, Pos.Y + Size.Y * 0.68f, GoldColor); }
		if (IsTargeted(i) || bActing)
		{
			const float Bob = 4.f * FMath::Abs(FMath::Sin(GetWorld()->GetRealTimeSeconds() * 4.f)), Big = IsTargeted(i) ? 28.f : 20.f;
			Image(TEXT("pointer"), Feet.X - Big * 0.5f, FMath::Max(74.f, Pos.Y - Big + 2.f) - Bob, Big, Big, IsTargeted(i) ? Paint8(255, 150, 130) : White);
		}
	}
}

// ---------------------------------------------------------------------------------------------
// Animated fighters
// ---------------------------------------------------------------------------------------------

void ABattleHUD::DrawFrame(UTexture2D* Sheet, int32 Columns, int32 Rows, int32 Frame, float X, float Y, float W, float H, const FLinearColor& Color, bool bGlow, float Turn)
{
	if (!Sheet) { return; }
	const FLinearColor Tint = bGlow ? FLinearColor(Color.R * Color.A, Color.G * Color.A, Color.B * Color.A, 1.f) : Color;   // adding light ignores alpha
	const float UW = 1.f / Columns, VH = 1.f / Rows;
	DrawTexture(Sheet, FMath::RoundToFloat((X + Origin.X) * S), FMath::RoundToFloat((Y + Origin.Y) * S), W * S, H * S, (Frame % Columns) * UW, (Frame / Columns) * VH, UW, VH, Tint,
		bGlow ? BLEND_Additive : BLEND_Translucent, 1.f, false, Turn, FVector2D(0.5f, 0.5f));
}

void ABattleHUD::Soft(const FVector2D& Center, float RadiusX, float RadiusY, const FLinearColor& Color, bool bGlow)
{
	constexpr int32 Parts = 24;
	const FLinearColor Edge(bGlow ? 0.f : Color.R, bGlow ? 0.f : Color.G, bGlow ? 0.f : Color.B, 0.f);
	auto At = [&](int32 i) { const float A = 2.f * PI * i / Parts; return FVector2D((Center.X + FMath::Cos(A) * RadiusX + Origin.X) * S, (Center.Y + FMath::Sin(A) * RadiusY + Origin.Y) * S); };
	TArray<FCanvasUVTri> Fan;
	for (int32 i = 0; i < Parts; ++i)
	{
		FCanvasUVTri& Tri = Fan.AddDefaulted_GetRef();
		Tri.V0_Pos = FVector2D((Center.X + Origin.X) * S, (Center.Y + Origin.Y) * S);
		Tri.V1_Pos = At(i);
		Tri.V2_Pos = At(i + 1);
		Tri.V0_Color = bGlow ? FLinearColor(Color.R * Color.A, Color.G * Color.A, Color.B * Color.A, 1.f) : Color;
		Tri.V1_Color = Tri.V2_Color = Edge;
	}
	FCanvasTriangleItem Item(Fan, GWhiteTexture);
	Item.BlendMode = bGlow ? SE_BLEND_Additive : SE_BLEND_Translucent;
	Canvas->DrawItem(Item);
}

/**
 * Which of the 36 frames a unit shows now. The order in every sheet:
 * 0-7 standing, 8 blink, 9-10 hurt, 11 guard, 12-21 attack, 22-29 cast, 30-32 falls, 33-35 victory.
 */
int32 ABattleHUD::FrameFor(int32 Index) const
{
	if (GM->TestFrame >= 0) { return GM->TestFrame; }
	const FBattle& Battle = GM->Battle;
	const FCombatant& Unit = Battle.Units[Index];
	static const ABattleGameMode::FMotion Still;
	const ABattleGameMode::FMotion& Motion = GM->Motions.IsValidIndex(Index) ? GM->Motions[Index] : Still;
	const float Now = GetWorld()->GetTimeSeconds() + Index * 0.61f;
	if (!Unit.Alive()) { return 30 + FMath::Clamp(FMath::FloorToInt(Motion.Hurt / 0.13f), 0, 2); }

	// How long each frame stays. A slow wind-up, one very short smear, then the hit is held.
	static const float Attack[] = { 0.07f, 0.08f, 0.10f, 0.04f, 0.08f, 0.10f, 0.07f, 0.07f, 0.07f, 0.07f };
	static const float Cast[] = { 0.08f, 0.10f, 0.14f, 0.12f, 0.10f, 0.12f, 0.12f, 0.08f };
	if (const ABattleGameMode::FSkillShow* Show = Motion.Act >= 0.f ? GM->Shows.Find(Motion.Skill) : nullptr)
	{
		float Left = Motion.Act;
		for (int32 i = 0; i < Show->Frames.Num(); ++i)
		{
			Left -= Show->Seconds[i];
			if (Left < 0.f) { return Show->Frames[i]; }
		}
	}
	else if (Motion.Act >= 0.f)
	{
		float Left = Motion.Act;
		const int32 Count = Motion.bWeapon ? UE_ARRAY_COUNT(Attack) : UE_ARRAY_COUNT(Cast);
		for (int32 i = 0; i < Count; ++i)
		{
			Left -= Motion.bWeapon ? Attack[i] : Cast[i];
			if (Left < 0.f) { return (Motion.bWeapon ? 12 : 22) + i; }
		}
	}
	if (Motion.Hurt < 0.34f) { return Motion.Hurt < 0.12f ? 9 : 10; }
	const bool bHappy = Battle.Result == (Unit.bEnemy ? EBattleResult::Defeat : EBattleResult::Victory);
	if (bHappy)                             { static const int32 Cheer[] = { 33, 34, 35, 34 }; return Cheer[FMath::FloorToInt(Now * 7.f) % 4]; }
	if (!Unit.Charging.IsEmpty())           { return 25 + FMath::FloorToInt(Now * 8.f) % 3; }
	if (Unit.Has(EStatus::Defending))       { return 11; }
	if (FMath::Frac(Now / 3.7f) < 0.035f)   { return 8; }
	return FMath::FloorToInt(Now * 8.f) % 8;
}

void ABattleHUD::DrawMagicCircle(int32 Index, const FVector2D& Feet)
{
	const FBattle& Battle = GM->Battle;
	if (!GM->Motions.IsValidIndex(Index) || Index != Battle.LastActor) { return; }
	const ABattleGameMode::FMotion& Motion = GM->Motions[Index];
	if (Motion.bWeapon || Motion.Act < 0.f || Motion.Act > 0.9f) { return; }
	FLinearColor Color = Battle.LastAct.Type == EDmg::None ? GoldColor : TypeColor(Battle.LastAct.Type);
	const float Alpha = FMath::Min(1.f, FMath::Min(Motion.Act / 0.12f, (0.9f - Motion.Act) / 0.2f));
	const float Grow = 0.6f + 0.4f * Ease(Motion.Act / 0.25f);
	const float W = 160.f * ABattleGameMode::PixelSize * GM->Stage().FighterSize * Grow * (Battle.Units[Index].Def->bBoss ? 1.5f : 1.f), H = W * 0.3f;
	Color.A = 0.25f * Alpha;
	Soft(Feet, W * 0.6f, W * 0.2f, Color, true);
	Color.A = Alpha;
	for (const bool bGlow : { false, true }) { DrawFrame(GM->Picture(TEXT("Fx/circle")), 8, 1, FMath::FloorToInt(Motion.Act * 20.f) % 8, Feet.X - W * 0.5f, Feet.Y - H * 0.5f, W, H, Color, bGlow); }
}

void ABattleHUD::DrawUnit(int32 Index, const FVector2D& Pos, const FVector2D& Size)
{
	const FCombatant& Unit = GM->Battle.Units[Index];
	const FString Name = GM->ArtNameFor(Unit), SheetName = TEXT("Anim/") + Name;
	const float Forward = Unit.bEnemy ? -1.f : 1.f;
	static const ABattleGameMode::FMotion Still;
	const ABattleGameMode::FMotion& Motion = GM->Motions.IsValidIndex(Index) ? GM->Motions[Index] : Still;
	FVector2D Feet = Pos + FVector2D(Size.X * 0.5f, Size.Y);

	// An attacker draws back, darts in with the smear frame, stays for the hit and walks back. A hit pushes back.
	const ABattleGameMode::FSkillShow* Show = GM->Shows.Find(Motion.Skill);
	const float Act = Motion.bWeapon && !Show ? Motion.Act : 10.f;
	auto StepAt = [&](float Time)
	{
		if (Time < 0.f || Time > 0.8f) { return 0.f; }
		const float Reach = Unit.Def->bBoss ? 46.f : 84.f;
		return Time < 0.24f ? -12.f * Ease(Time / 0.24f) : Time < 0.5f ? FMath::Lerp(-12.f, Reach, Ease((Time - 0.24f) / 0.09f)) : Reach * (1.f - FMath::SmoothStep(0.5f, 0.8f, Time));
	};
	float Shift = StepAt(Act);
	if (Unit.Alive() && Motion.Hurt < 0.3f) { Shift -= (Unit.Def->bBoss ? 9.f : 18.f) * FMath::Square(1.f - Motion.Hurt / 0.3f); }
	const FVector2D Ground = Feet;
	float Seen = 1.f;
	if (Show && Unit.Alive() && Motion.Act >= 0.f && Motion.Act < Show->Length())
	{
		const FVector2D Step = SkillStep(*Show, Motion.Act, Unit.Def->bBoss ? 46.f : 84.f, Seen);
		Shift += Step.X;
		Feet.Y -= Step.Y;
	}
	Feet.X += Shift * Forward;

	Soft(FVector2D(Feet.X, Ground.Y - 4.f), Size.X * (Unit.Alive() ? 0.62f : 0.8f), Size.X * 0.15f, FLinearColor(0.f, 0.f, 0.02f, 0.62f), false);
	DrawMagicCircle(Index, FVector2D(Feet.X, Ground.Y - 5.f));

	const float Gone = Unit.Alive() ? 0.f : FMath::Clamp((Motion.Hurt - 0.4f) / 0.5f, 0.f, 1.f);   // the fallen fade: enemies nearly away, friends only darker
	const float Dim = 1.f - 0.45f * Gone;
	const FLinearColor Tint(Dim, Dim, Dim, (Unit.bEnemy ? 1.f - 0.75f * Gone : 1.f) * Seen);
	if (UTexture2D* Sheet = GM->Picture(SheetName))
	{
		constexpr int32 Side = 6;
		const bool bPixels = GM->IsPixelArt(SheetName);
		const float Dot = GM->UnitsPerPixel(Unit);
		const float H = bPixels ? Sheet->GetSizeY() / GM->TexelsPerPixel(SheetName) / Side * Dot : Size.Y * 1.5f;
		const float W = H * Sheet->GetSizeX() / Sheet->GetSizeY();
		const float Under = bPixels ? 10.f * Dot : H * 0.06f;   // room under the feet in every frame
		UTexture2D* Best = GM->Picture(SheetName, H * Side * S);
		const int32 Frame = FrameFor(Index);
		const float X = Feet.X - W * 0.5f, Y = Feet.Y + Under - H;
		if (Act > 0.24f && Act < 0.42f)
		{
			// Two pale copies behind a fast step.
			for (const float Late : { 0.05f, 0.025f }) { DrawFrame(Best, Side, Side, Frame, X - (Shift - StepAt(Act - Late)) * Forward, Y, W, H, FLinearColor(0.6f, 0.75f, 1.f, Late > 0.03f ? 0.25f : 0.4f)); }
		}
		DrawFrame(Best, Side, Side, Frame, X, Y, W, H, Tint);
		if (Unit.Alive() && Motion.Hurt < 0.1f && (!Unit.bEnemy || Unit.Def->bPerson)) { DrawFrame(Best, Side, Side, Frame, X, Y, W, H, FLinearColor(1.f, 0.9f, 0.8f, 0.3f), true); }   // a short flash (the hurt frame of a monster is already pale)
	}
	else if (UTexture2D* Picture = GM->ArtFor(Unit, Size.Y * S))
	{
		// No animation sheet: the still picture breathes.
		const float Scale = FMath::Min(Size.Y / Picture->GetSizeY(), 1.25f * Size.X / Picture->GetSizeX());
		const float W = Picture->GetSizeX() * Scale, H = Picture->GetSizeY() * Scale * (Unit.Alive() ? 1.f + 0.012f * FMath::Sin(GetWorld()->GetTimeSeconds() * 2.4f + Index * 1.7f) : 1.f);
		DrawFrame(Picture, 1, 1, 0, Feet.X - W * 0.5f, Feet.Y - H, W, H, Tint);
	}
	else
	{
		Box(Feet.X - Size.X * 0.5f, Feet.Y - Size.Y, Size.X, Size.Y, Unit.Def->Color * Tint);
	}
}

// ---------------------------------------------------------------------------------------------
// Big pictures
// ---------------------------------------------------------------------------------------------

/** The box over the menu: a close-up of whoever acts now. */
void ABattleHUD::DrawIllustration()
{
	const TArray<FCombatant>& Units = GM->Battle.Units;
	if (GM->SpotIn <= 0.f || !Units.IsValidIndex(GM->SpotUnit)) { return; }
	const FCombatant& Unit = Units[GM->SpotUnit];
	const FString Id = GM->ArtNameFor(Unit), Bust = TEXT("Bust/") + Id;
	const FString Name = GM->Picture(Bust) ? Bust : Id;
	const UTexture2D* Full = GM->Picture(Name);
	if (!Full) { return; }
	const float In = Ease(GM->SpotIn), Size = GM->Stage().PortraitSize;
	const float W = 236.f * Size, H = 200.f * Size;
	const float X = FMath::Lerp(-W - Middle.X - 20.f, 10.f, In) + GM->Stage().MovePortrait.X, Y = BottomY + 4.f - H + GM->Stage().MovePortrait.Y;
	Panel(Unit.bEnemy ? TEXT("portrait_red") : TEXT("portrait"), X, Y, W, H, 24.f, 0.375f, 0.375f);

	// The picture keeps whole screen pixels (at 1080p) and always covers the box.
	const FVector Where = GM->FaceIn(Name);
	const float Edge = 9.f, BoxW = W - 2.f * Edge, BoxH = H - 2.f * Edge;
	const float PicW = Full->GetSizeX() / GM->TexelsPerPixel(Name), PicH = Full->GetSizeY() / GM->TexelsPerPixel(Name);
	const float Dot = FMath::Max3<float>(FMath::RoundToFloat(0.55f * BoxW / (Where.Z * PicW) * 1.5f) / 1.5f, BoxW / PicW, BoxH / PicH);
	const float UW = BoxW / (PicW * Dot), VH = BoxH / (PicH * Dot);
	const float U = FMath::Clamp(Where.X - UW * 0.5f, 0.f, 1.f - UW), V = FMath::Clamp(Where.Y - VH * 0.46f, 0.f, 1.f - VH);
	DrawTexture(GM->Picture(Name, PicH * Dot * S), FMath::RoundToFloat((X + Edge + Origin.X) * S), FMath::RoundToFloat((Y + Edge + Origin.Y) * S), BoxW * S, BoxH * S, U, V, UW, VH);
}

/** For the biggest skills: a band across the screen with the face and the skill's name. */
void ABattleHUD::DrawCutIn()
{
	const ABattleGameMode::FCutIn& Cut = GM->CutIn;
	const TArray<FCombatant>& Units = GM->Battle.Units;
	const float T = Cut.Age / ABattleGameMode::CutInSeconds;
	if (T < 0.f || T >= 1.f || !Units.IsValidIndex(Cut.Unit)) { return; }
	const FCombatant& Unit = Units[Cut.Unit];
	const float Open = Ease(T / 0.14f) * Ease((1.f - T) / 0.12f), Side = Unit.bEnemy ? -1.f : 1.f;
	const FLinearColor Color = Cut.Type == EDmg::None ? GoldColor : TypeColor(Cut.Type);
	const float L = -Middle.X - 10.f, R = 1290.f + Middle.X, Mid = 250.f, Half = 122.f * Open, Tilt = 0.f;
	Box(-Middle.X, -Middle.Y, 1280.f + 2.f * Middle.X, 720.f + 2.f * Middle.Y, FLinearColor(0.f, 0.f, 0.02f, 0.55f * Open));

	FLinearColor Deep = FMath::Lerp(Color, Paint8(14, 10, 34), 0.94f);
	Deep.A = 0.96f;
	Shape({ FVector2D(L, Mid - Half + Tilt), FVector2D(R, Mid - Half - Tilt), FVector2D(R, Mid + Half - Tilt), FVector2D(L, Mid + Half + Tilt) }, Deep);
	FRandomStream Rand(Cut.Unit * 31 + 7);
	for (int32 i = 0; i < 34; ++i)
	{
		// Speed lines.
		const float Long = Rand.FRandRange(120.f, 460.f), Speed = Rand.FRandRange(1400.f, 3200.f), Row = Rand.FRandRange(-0.94f, 0.94f) * Half, Span = R - L + Long;
		const float X = L - Long + FMath::Fmod(Rand.FRandRange(0.f, Span) + Cut.Age * Speed, Span), X0 = Side > 0.f ? L + R - X - Long : X;
		auto At = [&](float Along) { return FVector2D(Along, Mid + Row + Tilt * (1.f - 2.f * (Along - L) / (R - L))); };
		FLinearColor Line = i % 3 ? Color : White;
		Line.A = i % 3 ? 0.35f : 0.5f;
		Stroke(At(FMath::Max(L, X0)), At(FMath::Min(R, X0 + Long)), Line, i % 4 ? 1.5f : 4.f);
	}

	FLinearColor Halo = Color;
	for (int32 i = 0; i < 48; ++i)
	{
		Halo.A = 0.4f * FMath::Square(FMath::Sin((i + 0.5f) / 48.f * PI));   // light behind the face
		Box((Unit.bEnemy ? 930.f : 350.f) + (i - 24) * 18.f, Mid - Half, 18.f, 2.f * Half, Halo);
	}

	// The face, cut to the band. Monsters have no big picture, so their battle picture grows.
	const FString Id = GM->ArtNameFor(Unit), Bust = TEXT("Bust/") + Id;
	const bool bBust = GM->Picture(Bust) != nullptr;
	const FString Name = bBust ? Bust : Id;
	if (const UTexture2D* Full = GM->Picture(Name))
	{
		const FVector Where = GM->FaceIn(Name);
		const float Aspect = static_cast<float>(Full->GetSizeX()) / Full->GetSizeY();
		const float Dot = bBust ? FMath::RoundToFloat(ABattleGameMode::PortraitPixel(Full->GetSizeY() / GM->TexelsPerPixel(Name)) * 2.25f) / 1.5f : ABattleGameMode::PixelSize * (Unit.Def->bBoss ? 2.f : 3.f);   // whole screen pixels at 1080p
		const float W = GM->IsPixelArt(Name) ? Full->GetSizeX() / GM->TexelsPerPixel(Name) * Dot : 600.f, H = W / Aspect;
		const float Slide = 90.f * (1.f - Ease(T / 0.2f)) - 26.f * T;
		float X = (Unit.bEnemy ? 930.f + Slide : 350.f - Slide) - (Unit.bEnemy && bBust ? 1.f - Where.X : Where.X) * W;
		if (bBust) { X = Unit.bEnemy ? FMath::Max(X, 1280.f + Middle.X - W) : FMath::Min(X, -Middle.X); }   // the cut side of the picture stays outside the window
		const float Tall = 2.f * Half, V = FMath::Clamp(Where.Y + 0.05f - Tall * 0.5f / H, 0.f, FMath::Max(0.f, 1.f - Tall / H)), VH = FMath::Min(1.f, Tall / H);
		DrawTexture(GM->Picture(Name, H * S), FMath::RoundToFloat((X + Origin.X) * S), FMath::RoundToFloat((Mid - H * VH * 0.5f + Origin.Y) * S), W * S, H * VH * S, Unit.bEnemy && bBust ? 1.f : 0.f, V, Unit.bEnemy && bBust ? -1.f : 1.f, VH);
	}
	for (const float Edge : { -1.f, 1.f })
	{
		Stroke(FVector2D(L, Mid + Edge * Half + Tilt), FVector2D(R, Mid + Edge * Half - Tilt), InkColor, 12.f);
		Stroke(FVector2D(L, Mid + Edge * Half + Tilt), FVector2D(R, Mid + Edge * Half - Tilt), Color, 5.f);
	}
	if (Open > 0.6f)
	{
		const float X = Unit.bEnemy ? 400.f : 860.f, Pop = 1.f + 0.5f * FMath::Square(FMath::Max(0.f, 1.f - T / 0.18f));
		Say(Unit.DisplayName, X, Mid - 46.f, TextColor, 18.f, 0.5f, true, 3.f);
		Say(Cut.Name, X, Mid - 22.f - (Pop - 1.f) * 20.f, FMath::Lerp(Color, White, 0.45f), 42.f, 0.5f, true, 4.f, Pop);
	}
}

FLinearColor ABattleHUD::HPFor(const FCombatant& Unit) const
{
	const float Left = static_cast<float>(Unit.HP) / Unit.MaxHP;
	return Left > 0.5f ? HPColor : Left > 0.25f ? HPLow : FoeColor;
}

/** A short word on a dark band. */
void ABattleHUD::Tag(const FString& Text, float X, float Y, const FLinearColor& Color)
{
	const float W = Wide(Text, 13.f, true) + 54.f;
	Image(TEXT("plate"), X - W * 0.5f, Y - 1.f, W, 21.f);
	Say(Text, X, Y, Color, 13.f, 0.5f, true);
}

void ABattleHUD::DrawEnemyPlates()
{
	const FBattle& Battle = GM->Battle;
	// Without a boss the plates are narrower: the enemies stand wider apart.
	const bool bBoss = Battle.Units.ContainsByPredicate([](const FCombatant& Unit) { return Unit.bEnemy && Unit.Def->bBoss; });
	const float W = bBoss ? 314.f : 262.f, X = 1272.f - W;
	float Y = 84.f;
	for (int32 i = 0; i < Battle.Units.Num(); ++i)
	{
		const FCombatant& Unit = Battle.Units[i];
		if (!Unit.bEnemy) { continue; }
		const bool bTargeted = IsTargeted(i);
		const FSkillDef* Aimed = bTargeted && GM->bTargetAll && GM->Pending.Type == EActionType::Skill ? GM->Db.Skill(GM->Pending.SkillId) : nullptr;
		const FString Forecast = Aimed && Aimed->Kind == ESkillKind::Damage ? Battle.DescribeAttack(Battle.Current, *Aimed, i) : FString();

		FString Weak, Resist;
		int32 Unknown = 0;
		for (int32 Type = 0; Type < Combat::NumAffinityTypes; ++Type)
		{
			const EDmg Dmg = static_cast<EDmg>(Type);
			if (!Unit.Known.Contains(Dmg)) { ++Unknown; continue; }
			const float Affinity = Unit.AffinityOf(Dmg);
			if (Affinity > 1.01f)      { Weak += FString(Weak.IsEmpty() ? TEXT("") : TEXT(", ")) + Combat::DmgName(Dmg); }
			else if (Affinity < 0.99f) { Resist += FString(Resist.IsEmpty() ? TEXT("") : TEXT(", ")) + Combat::DmgName(Dmg) + (Affinity < -1.5f ? TEXT(" (repels)") : Affinity < 0.f ? TEXT(" (drains)") : FMath::IsNearlyZero(Affinity) ? TEXT(" (blocks)") : TEXT("")); }
		}

		if (Unit.Def->bBound)
		{
			// Helpers get a small plate.
			constexpr float H = 58.f;
			Panel(bTargeted ? TEXT("enemy_on") : TEXT("enemy"), X, Y, W, H, 15.f);
			Panel(TEXT("portrait_red"), X + 9.f, Y + 9.f, 40.f, 40.f, 14.f);
			Face(Unit, X + 13.f, Y + 13.f, 32.f, 32.f, false);
			Say(Unit.DisplayName, X + 58.f, Y + 7.f, Unit.Alive() ? TextColor : DimColor, 14.f, 0.f, true);
			for (int32 g = 0; g < Unit.MaxGuard; ++g) { Image(g < Unit.Guard ? TEXT("guard_on") : TEXT("guard_off"), X + W - 16.f - (Unit.MaxGuard - g) * 16.f, Y + 9.f, 16.f, 16.f); }
			Bar(X + 59.f, Y + 28.f, W - 77.f, 5.f, static_cast<float>(Unit.HP) / Unit.MaxHP, FoeColor);
			const FString Line = !Forecast.IsEmpty() ? Forecast : TEXT("Weak: ") + (Weak.IsEmpty() ? FString(TEXT("?")) : Weak) + (Unit.Alive() ? TEXT("   ") + StatusLine(Unit) : FString());
			Say(Fit(Line, W - 74.f, 12.f), X + 58.f, Y + 36.f, !Forecast.IsEmpty() || !Weak.IsEmpty() ? GoldColor : DimColor, 12.f);
			Y += H + 3.f;
			continue;
		}

		// Everything there is to say about this enemy, line by line; the plate grows to fit.
		struct FLine { FString Text; FLinearColor Color; };
		TArray<FLine> Lines;
		const float TextW = W - 28.f;
		auto Add = [&](const FString& Text, const FLinearColor& Color, int32 Max = 2) { for (const FString& Part : Wrap(Text, TextW, 13.f, Max)) { Lines.Add({ Part, Color }); } };
		if (!Forecast.IsEmpty()) { Add(Forecast, GoldColor); }
		else
		{
			const FString Untested = Unknown > 0 ? FString::Printf(TEXT("Untested: %d"), Unknown) : FString();
			const FString WeakLine = Weak.IsEmpty() ? FString() : TEXT("Weak: ") + Weak;
			Add(WeakLine + (WeakLine.IsEmpty() || Untested.IsEmpty() ? TEXT("") : TEXT("  |  ")) + Untested, Weak.IsEmpty() ? DimColor : GoldColor);
			if (!Resist.IsEmpty()) { Add(TEXT("Resists: ") + Resist, Paint8(176, 206, 255)); }
		}
		const FString Statuses = StatusLine(Unit);
		if (!Statuses.IsEmpty()) { Add(Statuses, VioletColor, 1); }
		if (!Unit.Charging.IsEmpty())
		{
			const FSkillDef* Charged = GM->Db.Skill(Unit.Charging);
			Add(FString::Printf(TEXT("CHARGING: %s next turn!%s"), Charged ? *Charged->Name : *Unit.Charging,
				Charged ? *FString::Printf(TEXT(" (%s, %s)"), *FBattle::SkillKind(*Charged), Charged->Target == ETarget::AllEnemies ? TEXT("hits everyone") : TEXT("hits one")) : TEXT("")), RedColor);
		}
		// What makes this boss special right now.
		if (Unit.Alive() && Unit.PhaseDef()) { Add(Unit.PhaseDef()->Name, GoldColor, 1); }
		if (Unit.Alive() && Unit.Stances().Num() > 1)
		{
			const TArray<FStanceDef>& Stances = Unit.Stances();
			Add(FString::Printf(TEXT("Shape: %s  (next turn: %s)"), *Stances[Unit.Stance].Name, *Stances[(Unit.Stance + 1) % Stances.Num()].Name), GoldColor);
		}
		if (Unit.Alive() && Unit.ReadMoves() > 0)
		{
			Add(FString::Printf(TEXT("Will block (your last %d moves):%s"), Unit.ReadMoves(), Unit.Read.Num() > 0 ? TEXT("") : TEXT(" none yet")), GoldColor);
			for (const FString& Move : Unit.Read) { Add(TEXT("   ") + Move, RedColor, 1); }
		}
		if (Unit.Alive() && Unit.Def->AllyShield > 0.f && Battle.Helpers(i) > 0)
		{
			Add(FString::Printf(TEXT("Helpers up: %d (takes %d%% less damage)"), Battle.Helpers(i), FMath::RoundToInt(100.f * Unit.Def->AllyShield * Battle.Helpers(i))), GoldColor);
		}
		if (Unit.Alive() && Unit.Def->Mechanic == TEXT("twinblood") && Unit.LastBlood != EDmg::None)
		{
			Add(FString::Printf(TEXT("Used %s: %s hits harder next"), Combat::DmgName(Unit.LastBlood), Unit.LastBlood == EDmg::Light ? TEXT("Dark") : TEXT("Light")), GoldColor);
		}

		const float H = 64.f + Lines.Num() * 16.f + 9.f;
		Panel(bTargeted ? TEXT("enemy_on") : TEXT("enemy"), X, Y, W, H, 20.f);
		Panel(TEXT("portrait_red"), X + 11.f, Y + 10.f, 52.f, 52.f, 16.f);
		Face(Unit, X + 16.f, Y + 15.f, 42.f, 42.f, false);
		const TCHAR* Rank = Unit.Def->bBoss ? TEXT("BOSS") : Unit.Def->bElite ? TEXT("ELITE") : TEXT("");
		Say(Fit(Unit.DisplayName, W - 144.f, 17.f, true), X + 72.f, Y + 6.f, Unit.Alive() ? TextColor : DimColor, 17.f, 0.f, true);
		Say(Rank, X + W - 20.f, Y + 9.f, GoldColor, 13.f, 1.f, true);
		Bar(X + 73.f, Y + 30.f, W - 190.f, 9.f, static_cast<float>(Unit.HP) / Unit.MaxHP, FoeColor);
		Say(FString::Printf(TEXT("%d / %d"), Unit.HP, Unit.MaxHP), X + W - 20.f, Y + 25.f, TextColor, 12.5f, 1.f);
		// the Edge gems start at the right side, the shields share the room that is left
		const float EdgeX = X + W - 22.f - 19.f * 0.82f * (i == Battle.Current && Battle.Solid + Battle.Flicker > 0 ? Battle.Solid + Battle.Flicker : Battle.EdgeFor(i) + (Unit.bPassed ? 1 : 0) + Unit.NextFlicker);
		const float GuardStep = FMath::Clamp((EdgeX - X - 71.f - 17.f - 6.f) / FMath::Max(1, Unit.MaxGuard - 1), 6.f, 17.f);
		for (int32 g = 0; g < Unit.MaxGuard; ++g) { Image(g < Unit.Guard ? TEXT("guard_on") : TEXT("guard_off"), X + 71.f + g * GuardStep, Y + 43.f, 17.f, 17.f); }
		if (Unit.Alive()) { DrawEdgeFor(i, EdgeX, Y + 42.f, 19.f); }
		for (int32 k = 0; k < Lines.Num(); ++k) { Say(Lines[k].Text, X + 16.f, Y + 64.f + k * 16.f, Lines[k].Color, 13.f); }
		Y += H + 4.f;
	}
}

void ABattleHUD::DrawPartyPanel()
{
	const FBattle& Battle = GM->Battle;
	TArray<int32> Fighting, Resting;
	for (int32 i = 0; i < Battle.Units.Num(); ++i)
	{
		if (!Battle.Units[i].bEnemy) { (Battle.Units[i].bReserve ? Resting : Fighting).Add(i); }
	}
	constexpr float Left = 392.f, Width = 570.f, Gap = 4.f;
	const float RestW = Resting.Num() > 0 ? 88.f : 0.f;
	const int32 Columns = Fighting.Num() <= 4 ? 2 : 3;
	const float W = (Width - (RestW > 0.f ? RestW + Gap : 0.f) - (Columns - 1) * Gap) / Columns, H = (BottomH - Gap) * 0.5f;
	for (int32 k = 0; k < Fighting.Num(); ++k)
	{
		const int32 i = Fighting[k];
		const FCombatant& Unit = Battle.Units[i];
		const float X = Left + (k % Columns) * (W + Gap), Y = BottomY + (k / Columns) * (H + Gap);
		const bool bActing = i == Battle.Current && Battle.Result == EBattleResult::Ongoing;
		Panel(bActing || IsTargeted(i) ? TEXT("card_on") : Unit.Alive() ? TEXT("card") : TEXT("card_off"), X, Y, W, H, 16.f);
		const bool bNarrow = W < 200.f;
		const float FaceW = bNarrow ? 40.f : 48.f;
		Panel(TEXT("portrait"), X + 8.f, Y + 8.f, FaceW, 52.f, 14.f, 0.375f, 0.375f, Unit.Alive() ? White : FLinearColor(0.45f, 0.45f, 0.5f));
		Face(Unit, X + 12.f, Y + 12.f, FaceW - 8.f, 44.f, false);

		const float TX = X + 15.f + FaceW, Right = X + W - 12.f, TW = Right - TX;
		const TCHAR* Note = !Unit.Alive() ? TEXT("down") : Unit.Def->bGuest ? TEXT("guest") : TEXT("");
		Say(Fit(Unit.DisplayName, TW, 15.f, true), TX, Y + 5.f, Unit.Alive() ? TextColor : RedColor, 15.f, 0.f, true);
		if (Unit.Def->Mechanic == TEXT("kindle")) { Say(FString::Printf(TEXT("Kindle %d"), Unit.Kindle), Right, Y + 8.f, GoldColor, 12.f, 1.f, true); }
		else { Say(Note, Right, Y + 8.f, Unit.Alive() ? DimColor : RedColor, 12.f, 1.f); }
		Say(TEXT("HP"), TX, Y + 24.f, DimColor, 12.f, 0.f, true);
		Say(FString::FromInt(Unit.HP) + (bNarrow ? TEXT("/") : TEXT(" / ")) + FString::FromInt(Unit.MaxHP), Right, Y + 23.f, TextColor, bNarrow ? 12.f : 13.f, 1.f, true);
		Bar(TX + 1.f, Y + 40.f, TW - 2.f, 6.f, static_cast<float>(Unit.HP) / Unit.MaxHP, HPFor(Unit));
		if (Unit.MaxSP > 0)
		{
			Say(TEXT("SP"), TX, Y + 47.f, DimColor, 12.f, 0.f, true);
			Say(FString::Printf(TEXT("%d"), Unit.SP), Right, Y + 47.f, TextColor, 12.f, 1.f, true);
			Bar(TX + 22.f, Y + 53.f, TW - 54.f, 4.f, static_cast<float>(Unit.SP) / Unit.MaxSP, SPColor);
		}
		else
		{
			Say(TEXT("Skills cost HP"), TX, Y + 47.f, RedColor, 12.f);
		}
		for (int32 f = 0; f < GM->Db.Tuning.MaxFocus; ++f) { Image(f < Unit.Focus ? TEXT("focus_on") : TEXT("focus_off"), X + 8.f + f * 11.f, Y + 63.f, 14.f, 14.f); }
		const float After = X + 72.f + (Unit.Active() ? DrawEdgeFor(i, X + 68.f, Y + 61.f, 18.f) + 6.f : 0.f);
		Say(Fit(StatusLine(Unit), Right - After, 12.f), After, Y + 63.f, VioletColor, 12.f);
	}
	const float RestH = Resting.Num() > 0 ? FMath::Min(H, (BottomH - (Resting.Num() - 1) * Gap) / Resting.Num()) : 0.f;
	for (int32 k = 0; k < Resting.Num(); ++k)
	{
		const FCombatant& Unit = Battle.Units[Resting[k]];
		const float X = Left + Width - RestW, Y = BottomY + k * (RestH + Gap);
		Panel(IsTargeted(Resting[k]) ? TEXT("card_on") : TEXT("card_off"), X, Y, RestW, RestH, 14.f);
		Face(Unit, X + 9.f, Y + 9.f, 30.f, FMath::Min(34.f, RestH - 26.f), false);
		Say(Unit.Alive() ? TEXT("reserve") : TEXT("down"), X + RestW - 9.f, Y + 8.f, Unit.Alive() ? DimColor : RedColor, 11.f, 1.f);
		Say(FString::FromInt(Unit.HP), X + RestW - 9.f, Y + 24.f, TextColor, 12.f, 1.f, true);
		if (RestH > 70.f) { Say(Fit(Unit.DisplayName, RestW - 16.f, 13.f, true), X + RestW * 0.5f, Y + 45.f, DimColor, 13.f, 0.5f, true); }
		Bar(X + 9.f, Y + RestH - 20.f, RestW - 18.f, 5.f, static_cast<float>(Unit.HP) / Unit.MaxHP, HPFor(Unit));
		if (Unit.MaxSP > 0) { Bar(X + 9.f, Y + RestH - 13.f, RestW - 18.f, 4.f, static_cast<float>(Unit.SP) / Unit.MaxSP, SPColor); }
	}
}

/** Everything about the character who is choosing a skill. */
void ABattleHUD::DrawActorPanel()
{
	const FBattle& Battle = GM->Battle;
	const FCombatant& Unit = Battle.Units[Battle.Current];
	constexpr float X = 392.f, W = 262.f, Y = BottomY, Right = X + W - 16.f, TX = X + 88.f;
	Panel(TEXT("card_on"), X, Y, W, BottomH, 20.f);
	Panel(TEXT("portrait"), X + 11.f, Y + 11.f, 68.f, 76.f, 18.f, 0.375f, 0.375f);
	Face(Unit, X + 17.f, Y + 17.f, 56.f, 64.f, false);
	Say(Fit(Unit.DisplayName, 90.f, 18.f, true), TX, Y + 8.f, TextColor, 18.f, 0.f, true);
	if (Unit.Def->Mechanic == TEXT("kindle")) { Say(FString::Printf(TEXT("Kindle %d"), Unit.Kindle), Right, Y + 12.f, GoldColor, 13.f, 1.f, true); }
	Say(TEXT("HP"), TX, Y + 34.f, DimColor, 13.f, 0.f, true);
	Say(FString::Printf(TEXT("%d / %d"), Unit.HP, Unit.MaxHP), Right, Y + 33.f, TextColor, 14.f, 1.f, true);
	Bar(TX + 1.f, Y + 52.f, Right - TX - 2.f, 7.f, static_cast<float>(Unit.HP) / Unit.MaxHP, HPFor(Unit));
	if (Unit.MaxSP > 0)
	{
		Say(TEXT("SP"), TX, Y + 62.f, DimColor, 13.f, 0.f, true);
		Say(FString::Printf(TEXT("%d / %d"), Unit.SP, Unit.MaxSP), Right, Y + 61.f, TextColor, 14.f, 1.f, true);
		Bar(TX + 1.f, Y + 80.f, Right - TX - 2.f, 6.f, static_cast<float>(Unit.SP) / Unit.MaxSP, SPColor);
	}
	else { Say(TEXT("Skills cost HP"), TX, Y + 62.f, RedColor, 13.f); }
	Say(TEXT("Focus"), X + 14.f, Y + 94.f, DimColor, 13.f, 0.f, true);
	for (int32 f = 0; f < GM->Db.Tuning.MaxFocus; ++f) { Image(f < Unit.Focus ? TEXT("focus_on") : TEXT("focus_off"), X + 54.f + f * 14.f, Y + 94.f, 17.f, 17.f); }
	Say(TEXT("Edge"), X + 142.f, Y + 94.f, DimColor, 13.f, 0.f, true);
	DrawEdgeFor(Battle.Current, X + 176.f, Y + 92.f, 21.f);
	const FString Statuses = StatusLine(Unit);
	const TArray<FString> Lines = Wrap(Statuses.IsEmpty() ? FString(TEXT("No buffs and no bad statuses")) : Statuses, W - 30.f, 13.f, 3);
	for (int32 i = 0; i < Lines.Num(); ++i) { Say(Lines[i], X + 14.f, Y + 116.f + i * 16.f, Statuses.IsEmpty() ? DimColor : VioletColor, 13.f, 0.f, !Statuses.IsEmpty()); }
}

void ABattleHUD::DrawMenu()
{
	const FBattle& Battle = GM->Battle;

	// The keys, on one line at the bottom.
	Box(-Middle.X - 12.f, 703.f, 1304.f + 2.f * Middle.X, 30.f + Middle.Y, Paint8(10, 12, 28, 0.86f));
	Image(TEXT("edge_on"), 10.f, 704.f, 15.f, 15.f);
	Say(TEXT("Edge (actions)"), 26.f, 704.f, DimColor, 12.f);
	Image(TEXT("focus_on"), 116.f, 704.f, 14.f, 14.f);
	Say(TEXT("Focus (3 = Burst)"), 132.f, 704.f, DimColor, 12.f);
	Image(TEXT("guard_on"), 236.f, 704.f, 14.f, 14.f);
	Say(TEXT("Guard"), 252.f, 704.f, DimColor, 12.f);
	Say(TEXT("M: Menu"), 306.f, 703.f, GoldColor, 13.f, 0.f, true);
	Zone(298.f, 701.f, 70.f, 19.f, ABattleGameMode::MenuButton);
	Say(FString::Printf(TEXT("Arrows, Enter, Backspace, mouse     1-9: fight     G: enemy level     [ ]: party level     T: auto (%s)     F: speed %dx     R: restart     F5: reload"),
		Battle.bAutoParty ? TEXT("ON") : TEXT("off"), GM->SpeedSetting), 1270.f, 704.f, DimColor, 12.f, 1.f);

	if (Battle.Result != EBattleResult::Ongoing || !Battle.Units.IsValidIndex(Battle.Current))
	{
		return;
	}
	const FCombatant& Unit = Battle.Units[Battle.Current];
	Origin += GM->Stage().MoveActionMenu;
	constexpr float X = 8.f, W = 378.f, Top = BottomY - 14.f;
	if (!Battle.bAwaitingInput)
	{
		// Nothing to choose: whose turn it is, and what they have left.
		Panel(TEXT("navy"), X, BottomY, W, BottomH, 22.f);
		Ribbon(Unit.bEnemy ? TEXT("ribbon_red") : TEXT("ribbon"), X - 2.f, Top, W + 4.f, 42.f);
		Say(Fit(Unit.DisplayName + TEXT("'s turn"), W - 100.f, 17.f, true), X + W * 0.5f, Top + 6.f, TextColor, 17.f, 0.5f, true);
		const float EdgeW = (Battle.Solid + Battle.Flicker) * 34.f * 0.82f;
		DrawEdge(X + (W - EdgeW) * 0.5f, BottomY + 58.f, Battle.Solid, Battle.Flicker, 34.f);
		// The last move somebody made ("Wren: Wildfire", "Bramble Wolf A: Bite -> Isel").
		const FString Mover = Battle.Units.IsValidIndex(Battle.LastActor) ? Battle.Units[Battle.LastActor].DisplayName + TEXT(": ") : FString();
		for (int32 i = Battle.Log.Num() - 1; i >= 0 && !Mover.IsEmpty(); --i)
		{
			if (!Battle.Log[i].StartsWith(Mover)) { continue; }
			Say(Fit(Battle.Log[i], W - 40.f, 15.f, true), X + W * 0.5f, BottomY + 34.f, TextColor, 15.f, 0.5f, true);
			break;
		}
		if (Battle.bAutoParty) { Say(TEXT("Auto-battle: press T to take control"), X + W * 0.5f, BottomY + 120.f, DimColor, 14.f, 0.5f); }
		return;
	}

	Panel(TEXT("paper"), X, BottomY, W, BottomH, 24.f, 48.f / 512.f, 48.f / 512.f);
	Ribbon(TEXT("ribbon"), X - 2.f, Top, W + 4.f, 42.f);
	Say(Fit(Unit.DisplayName + TEXT("'s turn"), 190.f, 17.f, true), X + 48.f, Top + 6.f, GoldColor, 17.f, 0.f, true);
	const float EdgeW = (Battle.Solid + Battle.Flicker) * 24.f * 0.82f;
	DrawEdge(X + W - 50.f - EdgeW, Top + 5.f, Battle.Solid, Battle.Flicker, 24.f);

	/** One menu line: the name (skills: with the color of their damage type) and a price on the right. */
	struct FRow { FString Name, Price; bool bOk = true; EDmg Type = EDmg::None; };
	TArray<FRow> Rows;
	int32 Cursor = GM->ListIndex;
	switch (GM->Menu)
	{
	case ABattleGameMode::EMenu::Root:
	{
		const FSkillDef* Burst = GM->Db.Skill(Unit.Def->BurstSkill);
		for (const FString& Option : GM->RootOptions())
		{
			FRow& Row = Rows.AddDefaulted_GetRef();
			Row.Name = Option;
			if (Option == TEXT("Burst"))
			{
				Row.bOk = Burst && Battle.CanUseSkill(Battle.Current, *Burst);
				Row.Price = FString::Printf(TEXT("%d/3"), Unit.Focus);
			}
			if (Option == TEXT("Swap")) { Row.bOk = GM->SwapList().Num() > 0 && !Battle.bSwapped; }
			if (Option == TEXT("Pass")) { Row.bOk = Battle.CanPass(Battle.Current); }
		}
		Cursor = GM->RootIndex;
		break;
	}
	case ABattleGameMode::EMenu::Skills:
	{
		for (const FSkillDef& Skill : GM->SkillList())
		{
			FRow& Row = Rows.AddDefaulted_GetRef();
			Row.Name = Skill.Name;
			Row.Price = Skill.Kind == ESkillKind::Passive ? FString(TEXT("passive")) : Skill.Has(TEXT("hpall")) ? FString(TEXT("ALL HP")) : Skill.HPCostPct > 0.f ? FString::Printf(TEXT("%d%% HP"), FMath::RoundToInt(Skill.HPCostPct * 100.f)) : FString::Printf(TEXT("%d SP"), Battle.SPCost(Battle.Current, Skill));
			Row.Type = Skill.Type;
			Row.bOk = Battle.CanUseSkill(Battle.Current, Skill);
		}
		break;
	}
	case ABattleGameMode::EMenu::Items:
		for (int32 i = 0; i < GM->Db.Items.Num(); ++i)
		{
			const int32 Count = Battle.ItemCounts.IsValidIndex(i) ? Battle.ItemCounts[i] : 0;
			Rows.Add({ GM->Db.Items[i].Name, FString::Printf(TEXT("x%d"), Count), Count > 0 });
		}
		break;
	case ABattleGameMode::EMenu::Swap:
		for (int32 Index : GM->SwapList())
		{
			const FCombatant& Reserve = Battle.Units[Index];
			Rows.Add({ Reserve.DisplayName, FString::Printf(TEXT("HP %d / %d"), Reserve.HP, Reserve.MaxHP) });
		}
		break;
	case ABattleGameMode::EMenu::Attune:
		for (int32 Index : Battle.AttuneOptions(Battle.Current))
		{
			const FFlameStats& Flame = Unit.Def->Flames[Index];
			FString Weak, Safe;
			for (const TPair<EDmg, float>& Pair : Flame.Affinity)
			{
				FString& Into = Pair.Value > 1.01f ? Weak : Safe;
				Into += (Pair.Value > 1.01f ? TEXT(" ") : Pair.Value > 0.01f ? TEXT(" resists ") : TEXT(" blocks ")) + FString(Combat::DmgName(Pair.Key));
			}
			Rows.Add({ FString::Printf(TEXT("%s: weak%s,%s"), *Flame.Name, *Weak, *Safe) });
		}
		break;
	case ABattleGameMode::EMenu::Target:
		if (GM->bTargetAll)
		{
			Rows.Add({ TEXT("All marked targets") });
			Cursor = 0;
		}
		else
		{
			for (int32 Index : GM->TargetOptions)
			{
				const FCombatant& Target = Battle.Units[Index];
				Rows.Add({ Target.DisplayName, FString::Printf(TEXT("HP %d / %d"), Target.HP, Target.MaxHP) });
			}
			Cursor = GM->TargetCursor;
		}
		break;
	}

	// Long lists have two columns: Left and Right jump between them.
	const int32 PerColumn = GM->MenuRows(Rows.Num()), Columns = FMath::DivideAndRoundUp(Rows.Num(), FMath::Max(1, PerColumn));
	const bool bSkills = GM->Menu == ABattleGameMode::EMenu::Skills;
	const float Room = bSkills ? 136.f : 102.f;   // the description of a skill is in its card, so the list gets the whole panel
	const float Step = FMath::Min(bSkills ? 25.f : 21.f, Room / FMath::Max(1, PerColumn)), Text = Step < 17.f ? 13.f : 14.5f;
	const float ColumnW = (W - 22.f) / FMath::Max(1, Columns);
	for (int32 i = 0; i < Rows.Num(); ++i)
	{
		const FRow& Row = Rows[i];
		const float L = X + 11.f + (i / PerColumn) * ColumnW, Y = BottomY + 29.f + (i % PerColumn) * Step, Right = L + ColumnW - 10.f, TextY = Y + (Step - 20.f) * 0.5f;
		const bool bHere = i == Cursor;
		if (!Battle.bAutoParty) { Zone(L, Y, ColumnW - 2.f, Step, i); }
		if (bHere) { Panel(TEXT("select"), L, Y - 1.f, ColumnW - 2.f, Step + 1.f, 48.f * (Step + 1.f) / 56.f, 0.12f, 0.3f); }
		const FLinearColor Color = !Row.bOk ? (bHere ? DimColor : PaperDim) : bHere ? TextColor : PaperInk;
		float NameX = L + 24.f;
		if (bSkills)
		{
			// The gem has the color of the damage type.
			const FVector2D Mid(L + 30.f, Y + Step * 0.5f);
			if (Row.Type != EDmg::None) { for (const float R : { 6.5f, 4.5f }) { Shape({ Mid + FVector2D(0.f, -R), Mid + FVector2D(R, 0.f), Mid + FVector2D(0.f, R), Mid + FVector2D(-R, 0.f) }, R > 5.f ? InkColor : TypeColor(Row.Type)); } }
			NameX = L + 41.f;
		}
		const float PriceW = Row.Price.IsEmpty() ? 0.f : Wide(Row.Price, 12.5f, true) + 6.f;
		// A long name gets smaller letters before it is cut.
		float NameSize = Text;
		while (NameSize > 11.5f && Wide(Row.Name, NameSize, true) > Right - NameX - PriceW) { NameSize -= 0.5f; }
		Say(Fit(Row.Name, Right - NameX - PriceW, NameSize, true), NameX, TextY + (Text - NameSize) * 0.6f, Color, NameSize, 0.f, true);
		Say(Row.Price, Right, TextY + 1.5f, Color, 12.5f, 1.f, true);
	}
	if (bSkills) { return; }
	Box(X + 22.f, BottomY + 134.f, W - 44.f, 1.f, PaperDim);
	const TArray<FString> About = Wrap(GM->HoveredDescription(), W - 40.f, 13.f, 2);
	for (int32 i = 0; i < About.Num(); ++i) { Say(About[i], X + 20.f, BottomY + 136.f + i * 15.f, PaperRed, 13.f); }
}

/** The big card for the skill you are looking at. Only while you choose a skill or its target: then the log is covered. */
bool ABattleHUD::DrawSkillCard()
{
	FSkillDef Skill;
	int32 Target = INDEX_NONE;
	const FBattle& Battle = GM->Battle;
	if (Battle.Result != EBattleResult::Ongoing || GM->Menu == ABattleGameMode::EMenu::Root || !GM->HoveredSkill(Skill, Target)) { return false; }
	constexpr float X = 658.f, W = 614.f, Y = BottomY, H = BottomH;
	Panel(TEXT("navy"), X, Y, W, H, 22.f);
	const FString Cost = Skill.Kind == ESkillKind::Passive ? FString(TEXT("passive")) : Skill.bBurst ? FString::Printf(TEXT("%d Focus%s"), Skill.FocusCost, Skill.Has(TEXT("hpcurrent")) ? TEXT(" + half HP") : TEXT(""))
		: Skill.Has(TEXT("hpall")) ? FString(TEXT("ALL HP but 1")) : Skill.HPCostPct > 0.f ? FString::Printf(TEXT("%d%% HP"), FMath::RoundToInt(Skill.HPCostPct * 100.f))
		: Skill.Id == TEXT("attack") ? FString(TEXT("free, +1 Focus")) : FString::Printf(TEXT("%d SP"), Battle.SPCost(Battle.Current, Skill));
	const FLinearColor KindColor = Skill.Kind == ESkillKind::Damage ? FMath::Lerp(TypeColor(Skill.Type), White, 0.35f) : TextColor;
	const float NameW = Wide(Skill.Name, 20.f, true);
	Say(Skill.Name, X + 20.f, Y + 7.f, GoldColor, 20.f, 0.f, true);
	Say(FBattle::SkillKind(Skill), X + 32.f + NameW, Y + 12.f, KindColor, 15.f);
	Say(Cost, X + W - 20.f, Y + 10.f, TextColor, 17.f, 1.f, true);
	Box(X + 18.f, Y + 34.f, W - 36.f, 1.f, Paint8(222, 176, 92, 0.7f));

	// Label and text share a line; long texts wrap. As big as possible: first one wide column, then two, then smaller letters.
	const TArray<FSkillLine> Lines = Battle.SkillLines(Battle.Current, Skill, Target);
	const FString About = GM->Menu == ABattleGameMode::EMenu::Skills && Skill.Kind != ESkillKind::Passive ? GM->HoveredDescription() : FString();
	struct FRow { FString Label, Text; FLinearColor Color; float Indent; };
	TArray<FRow> Rows;
	TArray<FString> Intro;
	float Pixels = 15.f, Step = 19.f, ColumnW = W - 38.f;
	int32 PerColumn = 1;
	struct FTry { float Pixels; int32 Columns; };
	for (const FTry Try : { FTry{ 15.5f, 1 }, FTry{ 15.5f, 2 }, FTry{ 14.5f, 2 }, FTry{ 13.5f, 2 }, FTry{ 12.5f, 2 }, FTry{ 11.5f, 2 }, FTry{ 10.5f, 2 } })
	{
		Rows.Reset();
		Pixels = Try.Pixels;
		Step = Pixels * 1.27f;
		ColumnW = (W - 38.f - (Try.Columns - 1) * 18.f) / Try.Columns;
		Intro = About.IsEmpty() ? TArray<FString>() : Wrap(About, W - 38.f, Pixels, 3);
		for (const FSkillLine& Line : Lines)
		{
			const FLinearColor Color = Line.Mood == FSkillLine::EMood::Good ? Paint8(150, 240, 150) : Line.Mood == FSkillLine::EMood::Bad ? VioletColor : GoldColor;
			const float Indent = Wide(Line.Label, Pixels, true) + 8.f;
			// The first row starts after the label, the others at the left edge.
			TArray<FString> Words;
			Line.Text.ParseIntoArray(Words, TEXT(" "));
			FString Row;
			bool bFirst = true;
			for (const FString& Word : Words)
			{
				const FString Longer = Row.IsEmpty() ? Word : Row + TEXT(" ") + Word;
				if (!Row.IsEmpty() && Wide(Longer, Pixels) > ColumnW - (bFirst ? Indent : 12.f))
				{
					Rows.Add({ bFirst ? Line.Label : FString(), Row, Color, bFirst ? Indent : 12.f });
					Row = Word;
					bFirst = false;
				}
				else { Row = Longer; }
			}
			Rows.Add({ bFirst ? Line.Label : FString(), Row, Color, bFirst ? Indent : 12.f });
		}
		PerColumn = FMath::Max(1, FMath::FloorToInt((H - 50.f) / Step) - Intro.Num());
		if (Rows.Num() <= PerColumn * Try.Columns) { break; }
	}
	if (Rows.Num() > PerColumn)
	{
		// Both columns about equally long, and no text is cut in two.
		int32 Half = FMath::DivideAndRoundUp(Rows.Num(), 2);
		while (Half < PerColumn && Rows.IsValidIndex(Half) && Rows[Half].Label.IsEmpty()) { ++Half; }
		if (Rows.Num() - Half <= PerColumn) { PerColumn = Half; }
	}
	for (int32 i = 0; i < Intro.Num(); ++i) { Say(Intro[i], X + 20.f, Y + 39.f + i * Step, TextColor, Pixels); }
	for (int32 i = 0; i < Rows.Num(); ++i)
	{
		const float RowX = X + 20.f + (i / PerColumn) * (ColumnW + 18.f), RowY = Y + 40.f + (Intro.Num() + i % PerColumn) * Step;
		Say(Rows[i].Label, RowX, RowY, Rows[i].Color, Pixels, 0.f, true);
		Say(Rows[i].Text, RowX + Rows[i].Indent, RowY, TextColor, Pixels);
	}
	return true;
}

void ABattleHUD::DrawLog()
{
	if (!GM->Stage().bShowBattleLog) { return; }
	const TArray<FString>& Lines = GM->Battle.Log;
	constexpr float X = 968.f, Y = BottomY, W = 304.f, H = BottomH;
	Panel(TEXT("navy"), X, Y, W, H, 22.f);
	Say(TEXT("Battle log"), X + W * 0.5f, Y + 9.f, GoldColor, 14.f, 0.5f, true);
	// The newest lines that fit. A long line takes two rows.
	struct FRow { FString Text; FLinearColor Color; };
	TArray<FRow> Rows;
	for (int32 i = Lines.Num() - 1; i >= 0; --i)
	{
		const FString& Line = Lines[i];
		const bool bBad = Line.StartsWith(TEXT("EDGE")) || Line.StartsWith(TEXT("Blocked")) || Line.StartsWith(TEXT("Drained")) || Line.StartsWith(TEXT("Repelled")) || Line.StartsWith(TEXT("Dodged")) || Line.StartsWith(TEXT("BREAK"));
		const bool bDetail = Line.StartsWith(TEXT(" "));
		const FLinearColor Color = bBad ? RedColor : Line.Contains(TEXT("gains Poise")) ? GoldColor : bDetail ? DimColor : TextColor;
		const TArray<FString> Parts = Wrap(Line, W - (bDetail ? 42.f : 32.f), 13.f, 2);
		if (Rows.Num() + Parts.Num() > 7) { break; }
		for (int32 k = Parts.Num() - 1; k >= 0; --k) { Rows.Insert({ (bDetail || k > 0 ? TEXT("   ") : TEXT("")) + Parts[k], Color }, 0); }
	}
	for (int32 i = 0; i < Rows.Num(); ++i) { Say(Rows[i].Text, X + 16.f, Y + 31.f + i * 18.f, Rows[i].Color, 13.f); }
}

void ABattleHUD::DrawResult()
{
	const FBattle& Battle = GM->Battle;
	if (Battle.Result == EBattleResult::Ongoing || GM->ResultWindowAge() < 0.f)
	{
		return;
	}
	const bool bWon = Battle.Result == EBattleResult::Victory;
	const TCHAR* Title = bWon ? TEXT("Victory") : Battle.Result == EBattleResult::Defeat ? TEXT("Defeat") : TEXT("Escaped");
	Box(-Middle.X, -Middle.Y, 1280.f + 2.f * Middle.X, 720.f + 2.f * Middle.Y, Paint8(6, 6, 18, 0.45f));
	Panel(TEXT("paper"), 390.f, 170.f, 500.f, 236.f, 30.f, 48.f / 512.f, 48.f / 512.f);
	Ribbon(bWon ? TEXT("ribbon") : TEXT("ribbon_red"), 420.f, 130.f, 440.f, 84.f);
	Say(Title, 640.f, 136.f, GoldColor, 38.f, 0.5f, true, 2.f);
	const FBattleStats& St = Battle.Stats;
	Say(FString::Printf(TEXT("Turns %d     Party KOs %d     Breaks %d"), St.Turns, St.PartyKOs, St.Breaks), 640.f, 228.f, PaperInk, 16.f, 0.5f, true);
	Say(FString::Printf(TEXT("Edge won %d, lost %d     (enemy won %d, lost %d)"), St.Bonus, St.Lost, St.EnemyBonus, St.EnemyLost), 640.f, 256.f, PaperInk, 15.f, 0.5f);
	Say(FString::Printf(TEXT("Poise gained %d     Poise crits %d     Dodges %d"), St.Poises, St.PoiseCrits, St.Dodges), 640.f, 282.f, PaperInk, 15.f, 0.5f);
	GM->Zones.Reset();
	const TArray<FString> Choices = GM->ResultChoices();
	const float Wide1 = 148.f, Gap = 10.f, Left = 640.f - (Choices.Num() * (Wide1 + Gap) - Gap) * 0.5f;
	for (int32 i = 0; i < Choices.Num(); ++i) { Button(Choices[i], Left + i * (Wide1 + Gap), 318.f, Wide1, 42.f, i, i == GM->ChoiceCursor); }
	Say(TEXT("Arrows and Enter, or the mouse     R: fight again     M: main menu"), 640.f, 370.f, PaperRed, 13.f, 0.5f, true);
}

// ---------------------------------------------------------------------------------------------
// Floating text: big numbers for damage and healing, words on a dark band for everything else
// ---------------------------------------------------------------------------------------------

void ABattleHUD::DrawFloats()
{
	// First every dark band, then every text: a band never hides somebody else's text.
	for (const bool bBands : { true, false })
	for (const ABattleGameMode::FFloatText& Float : GM->Floats)
	{
		if (!GM->Battle.Units.IsValidIndex(Float.Unit)) { continue; }
		const FVector2D Pos = UnitPos(Float.Unit), Size = UnitSize(Float.Unit);
		const float Fade = FMath::Clamp((ABattleGameMode::FloatSeconds - Float.Age) / 0.35f, 0.f, 1.f);
		const float Pop = 1.f + 0.7f * FMath::Square(FMath::Max(0.f, 1.f - Float.Age / 0.14f));   // lands from big to normal
		// Many hits at once: a full column continues in a second one next to it, above the panels.
		const float Start = FMath::Max(104.f, Pos.Y - 14.f);
		const int32 Rows = FMath::Max(3, FMath::FloorToInt((416.f - Start) / 33.f));
		const float X = Pos.X + Size.X * 0.5f + (Float.Row / Rows) * 118.f;
		const float Y = Start + (Float.Row % Rows) * 33.f - 10.f * FMath::Min(1.f, Float.Age);

		// "CRIT WEAK 512" is a word part and a number part.
		int32 Cut = Float.Text.Len();
		while (Cut > 0 && (FChar::IsDigit(Float.Text[Cut - 1]) || Float.Text[Cut - 1] == TEXT('+'))) { --Cut; }
		const FString Number = Float.Text.Mid(Cut), Word = Float.Text.Left(Cut).TrimEnd();
		const bool bNumber = !Number.IsEmpty() && (Word.IsEmpty() || Word.Contains(TEXT("WEAK")) || Word.Contains(TEXT("CRIT")) || Word.Contains(TEXT("DRAIN")) || Word.Contains(TEXT("REPEL")) || Word.Contains(TEXT("BURN")) || Word.Contains(TEXT("BLEED")) || Word.Contains(TEXT("POISON")));
		FLinearColor Color = FLinearColor::FromSRGBColor(Float.Color.ToFColor(false));
		Color.A = Fade;
		if (!bNumber)
		{
			const float W = Wide(Float.Text, 17.f, true) * Pop + 76.f;
			const float Mid = FMath::Max(X, W * 0.5f - 30.f);   // long words stay on the screen
			if (bBands) { Image(TEXT("plate"), Mid - W * 0.5f, Y + 1.f, W, 27.f, FLinearColor(1.f, 1.f, 1.f, Fade)); }
			else { Say(Float.Text, Mid, Y + 3.f - (Pop - 1.f) * 9.f, Color, 17.f, 0.5f, true, 2.f, Pop); }
			continue;
		}
		if (bBands) { continue; }
		const float Big = Word.Contains(TEXT("CRIT")) ? 38.f : 32.f;
		const float WordW = Word.IsEmpty() ? 0.f : Wide(Word, 16.f, true) + 6.f, NumberW = Wide(Number, Big, true) * Pop;
		const float Left = FMath::Max(6.f, X - (WordW + NumberW) * 0.5f);
		if (!Word.IsEmpty()) { Say(Word, Left, Y + 10.f, Color, 16.f, 0.f, true, 3.f); }
		Say(Number, Left + WordW, Y - 7.f - (Pop - 1.f) * 16.f, Color, Big, 0.f, true, 3.5f, Pop);
	}
}

// ---------------------------------------------------------------------------------------------
// Skill effects: sheets of 10 frames in ProtoData/Fx, with light on the ground
// ---------------------------------------------------------------------------------------------

void ABattleHUD::DrawEffects()
{
	for (const ABattleGameMode::FEffect& Effect : GM->Effects)
	{
		if (GM->Battle.Units.IsValidIndex(Effect.Fx.Unit)) { DrawEffect(Effect); }
	}
}

void ABattleHUD::DrawEffect(const ABattleGameMode::FEffect& Effect)
{
	constexpr float Life = 0.62f;
	constexpr int32 Frames = 10;
	const TArray<FCombatant>& Units = GM->Battle.Units;
	const FVector2D Size = UnitSize(Effect.Fx.Unit), Pos = UnitPos(Effect.Fx.Unit);
	const FVector2D Mid = Pos + Size * 0.5f, Feet = Pos + FVector2D(Size.X * 0.5f, Size.Y);
	const bool bHit = Effect.Fx.Kind == EFxKind::Hit;
	FLinearColor Color = bHit ? TypeColor(Effect.Fx.Type) : Effect.Fx.Kind == EFxKind::Heal ? Paint8(120, 255, 130) : Effect.Fx.Kind == EFxKind::Buff ? GoldColor : Effect.Fx.Kind == EFxKind::Debuff ? Paint8(170, 80, 240) : Paint8(140, 200, 255);

	const ABattleGameMode::FSkillShow* Show = Effect.Fx.Kind == EFxKind::Guard ? nullptr : GM->Shows.Find(Effect.Fx.Skill);
	UTexture2D* Sheet = Show ? GM->Picture(TEXT("Fx/skills/") + Effect.Fx.Skill) : nullptr;
	if (Sheet && (Effect.Age >= 0.f || !Show->bFly))
	{
		// This skill has pictures of its own: 4 x 3, with the ground 10 pixels above the bottom.
		const float T = Effect.Age / Show->Life;
		if (T < 0.f || T >= 1.f) { return; }
		const float Dot = 8.f / 9.f * GM->Stage().FighterSize;
		float W = Sheet->GetSizeX() / 4.f * Dot, H = Sheet->GetSizeY() / 3.f * Dot;
		FVector2D Base = Feet;
		if (Show->bAll)
		{
			// One picture for everybody it reaches, drawn by the first of them.
			TSet<int32> Reached;
			for (const ABattleGameMode::FEffect& Other : GM->Effects)
			{
				if (Other.Act != Effect.Act || Other.Fx.Skill != Effect.Fx.Skill || !Units.IsValidIndex(Other.Fx.Unit) || Units[Other.Fx.Unit].bEnemy != Units[Effect.Fx.Unit].bEnemy) { continue; }
				if (Reached.Num() == 0 && &Other != &Effect) { return; }
				Reached.Add(Other.Fx.Unit);
			}
			Base = FVector2D::ZeroVector;
			float Tall = 0.f;
			for (const int32 One : Reached) { Base += UnitPos(One) + UnitSize(One) * FVector2D(0.5f, 1.f); Tall = FMath::Max(Tall, static_cast<float>(UnitSize(One).Y)); }
			const float Grow = FMath::Clamp(Tall / 215.f, 1.f, 1.25f);
			W *= Grow;
			H *= Grow;
			Base = Base / FMath::Max(1, Reached.Num()) + FVector2D(0.f, 8.f);
		}
		else
		{
			const float Grow = FMath::Clamp(Size.Y / 188.f, 0.75f, 1.65f);   // the pictures fit a person; a giant gets a bigger one
			W *= Grow;
			H *= Grow;
			if (bHit) { Base.X += FRandomStream(Effect.Seed).FRandRange(-0.08f, 0.08f) * Size.X; }
		}
		Color.A = 0.14f * FMath::Square(1.f - T);
		Soft(Base, W * 0.42f, W * 0.1f, Color, true);
		const float Under = 10.f * H / (Sheet->GetSizeY() / 3.f);
		DrawFrame(Sheet, 4, 3, FMath::Min(11, FMath::FloorToInt(T * 12.f)), Base.X - W * 0.5f, Base.Y + Under - H, W, H, FLinearColor::White);
		return;
	}
	if (Effect.Age < 0.f)
	{
		// A spell flies from the caster to the target.
		const float T = 1.f + Effect.Age / ABattleGameMode::FlightSeconds;
		if (T < 0.f || !bHit || !IsMagic(Effect.Fx.Type) || !Units.IsValidIndex(Effect.From) || Units[Effect.From].bEnemy == Units[Effect.Fx.Unit].bEnemy) { return; }
		UTexture2D* Bolt = GM->Picture(TEXT("Fx/fly_") + FxName(Effect.Fx));
		const FVector2D From = UnitPos(Effect.From) + UnitSize(Effect.From) * FVector2D(Units[Effect.From].bEnemy ? 0.2f : 0.9f, 0.32f);
		auto Along = [&](float K) { return FMath::Lerp(From, Mid, K) - FVector2D(0.f, 46.f * FMath::Sin(K * PI)); };
		const FVector2D At = Along(T * T), Way = Along(FMath::Min(1.f, T * T + 0.03f)) - Along(FMath::Max(0.f, T * T - 0.03f));
		const float W = 64.f * ABattleGameMode::PixelSize * 1.4f, H = W * 0.75f;
		Color.A = 0.16f;
		Soft(At, 52.f, 52.f, Color, true);
		for (const bool bGlow : { false, true }) { DrawFrame(Bolt, 4, 1, FMath::FloorToInt(T * 8.f) % 4, At.X - W * 0.5f, At.Y - H * 0.5f, W, H, FLinearColor(1.f, 1.f, 1.f, bGlow ? 0.15f : 1.f), bGlow, FMath::RadiansToDegrees(FMath::Atan2(Way.Y, Way.X))); }
		return;
	}
	const float T = Effect.Age / Life;
	if (T >= 1.f) { return; }
	const float Tier = !bHit ? 1.f : Effect.Fx.Tier == ETier::Small ? 0.85f : Effect.Fx.Tier == ETier::Heavy ? 1.3f : Effect.Fx.Tier >= ETier::Ultra ? 1.7f : 1.f;
	const float W = 128.f * ABattleGameMode::PixelSize * Tier * FMath::Clamp(Size.Y / 150.f, 0.85f, 1.7f);
	const FString Name = FxName(Effect.Fx);
	// Flames, ice, lightning and light stand on the ground; the others are around the body.
	const bool bGround = Name == TEXT("fire") || Name == TEXT("ice") || Name == TEXT("electric") || Name == TEXT("light") || Name == TEXT("heal") || Name == TEXT("buff");
	FRandomStream Rand(Effect.Seed);
	FVector2D At = bGround ? Feet + FVector2D(0.f, 2.f - W * 0.37f) : Mid;
	if (bHit) { At += FVector2D(Rand.FRandRange(-0.14f, 0.14f) * Size.X, bGround ? 0.f : Rand.FRandRange(-0.1f, 0.1f) * Size.Y); }

	// The effect lights up the ground and the unit.
	const float Flash = FMath::Square(1.f - T);
	int32 Together = 0;   // many effects at once share the light, or the screen turns white
	for (const ABattleGameMode::FEffect& Other : GM->Effects) { Together += Other.Age > -0.2f && Other.Age < Life ? 1 : 0; }
	const float Share = 1.f / FMath::Max(1.f, static_cast<float>(Together));
	Color.A = 0.16f * Flash * FMath::Sqrt(Share);   // little: the backgrounds are bright already
	Soft(Feet, W * 0.95f, W * 0.27f, Color, true);
	Color.A = 0.07f * Flash * Share;
	Soft(Mid, W * 0.8f, W * 0.8f, Color, true);
	const float Turn = Name == TEXT("slash") ? Rand.FRandRange(-22.f, 22.f) : 0.f;
	for (const bool bGlow : { false, true })
	{
		DrawFrame(GM->Picture(TEXT("Fx/") + Name), Frames, 1, FMath::Min(Frames - 1, FMath::FloorToInt(T * Frames)), At.X - W * 0.5f, At.Y - W * 0.5f, W, W, FLinearColor(1.f, 1.f, 1.f, bGlow ? 0.22f * Share : 1.f), bGlow, Turn);
	}
}

// ---------------------------------------------------------------------------------------------
// Main menu, in-game menu and the how-to-play page
// ---------------------------------------------------------------------------------------------

/** The enemy of the stage under the cursor, big at the right. */
void ABattleHUD::DrawStageArt(const FString& Id, bool bEnemyFace)
{
	const FString Bust = TEXT("Bust/") + Id, Name = GM->Picture(Bust) ? Bust : Id;
	const bool bBust = Name == Bust;
	const UTexture2D* Full = GM->Picture(Name);
	if (!Full) { return; }
	const float In = Ease(GM->CursorAge / 0.3f), Time = GetWorld()->GetTimeSeconds();
	float H = 440.f;
	if (GM->IsPixelArt(Name))
	{
		// Whole steps of the pixel size, as big as there is room for.
		const float Rows = Full->GetSizeY() / GM->TexelsPerPixel(Name);
		H = Rows * (bBust ? ABattleGameMode::PortraitPixel(Rows) : ABattleGameMode::PixelSize);
		H *= bBust ? 1.f : H * 2.f <= 400.f ? 2.f : H * 1.5f <= 400.f ? 1.5f : 1.f;
	}
	const float W = H * Full->GetSizeX() / Full->GetSizeY();
	const float X = 906.f - W * 0.5f + 40.f * (1.f - In), Bottom = bBust ? 500.f : 474.f, Y = Bottom - H + 2.f * FMath::Sin(Time * 1.8f);
	if (bBust) { Soft(FVector2D(906.f, 300.f), W * 0.9f, 300.f, FLinearColor(0.01f, 0.01f, 0.05f, 0.5f * In), false); }
	else { Soft(FVector2D(906.f, Bottom - 12.f), W * 0.5f, 26.f, FLinearColor(0.f, 0.f, 0.02f, 0.6f * In), false); }
	const bool bTurn = bBust && bEnemyFace;   // big pictures face right, enemies look at the list
	DrawTexture(GM->Picture(Name, H * S), FMath::RoundToFloat((X + Origin.X) * S), FMath::RoundToFloat((Y + Origin.Y) * S), W * S, H * S, bTurn ? 1.f : 0.f, 0.f, bTurn ? -1.f : 1.f, 1.f, FLinearColor(1.f, 1.f, 1.f, In));
}

void ABattleHUD::DrawMainMenu()
{
	const ABattleStage& Stage = GM->Stage();
	const FCombatDatabase& Db = GM->Db;
	const int32 Count = Db.Encounters.Num();

	// The painting gets dark at the left, under the list.
	Shade(0.05f);
	for (int32 i = 0; i < 180; ++i)
	{
		const float From = i == 0 ? -Middle.X : i * 4.f;
		Box(From, -Middle.Y, (i + 1) * 4.f - From, 720.f + 2.f * Middle.Y, Paint8(12, 16, 52, 0.62f * (1.f - FMath::SmoothStep(0.35f, 1.f, i / 180.f))));
	}

	const FString Title = Stage.Title.IsEmpty() ? FString(FApp::GetProjectName()).ToUpper() : Stage.Title;
	const UTexture2D* Logo = Stage.Title.IsEmpty() ? GM->UiArt(TEXT("logo")) : nullptr;   // your own Title in the BattleStage actor is written with letters
	if (Logo) { const float LogoW = 88.f * Logo->GetSizeX() / Logo->GetSizeY(); Image(TEXT("logo"), 36.f, 3.f, LogoW, 88.f); }
	else Say(Fit(Title, 1180.f, Stage.TitleSize, true), 46.f, 18.f + (56.f - Stage.TitleSize) * 0.6f, GoldColor, Stage.TitleSize, 0.f, true, 3.f);
	Say(Stage.Subtitle, 50.f, 92.f, TextColor, 16.f);
	const FString Won = FString::Printf(TEXT("Cleared %d / %d"), Db.Encounters.FilterByPredicate([this](const FEncounterDef& One) { return GM->Cleared.Contains(One.Id); }).Num(), Count);
	Say(Won, 516.f, 92.f, TextColor, 14.f, 1.f);

	auto MainEnemy = [&Db](const FEncounterDef& Fight)
	{
		const FUnitDef* Best = nullptr;
		for (const FString& Id : Fight.Enemies)
		{
			const FUnitDef* Unit = Db.Units.Find(Id);
			auto Rank = [](const FUnitDef* One) { return !One ? -1 : One->bBoss ? 2 : One->bElite ? 1 : 0; };
			if (Rank(Unit) > Rank(Best)) { Best = Unit; }
		}
		return Best;
	};
	auto KindOf = [](const FUnitDef* Enemy) { return !Enemy ? TEXT("") : Enemy->bBoss ? TEXT("Boss") : Enemy->bElite ? TEXT("Elite") : TEXT("Normal"); };

	// ---- The list
	constexpr float X = 40.f, W = 480.f, Top = 118.f;
	const float Step = FMath::Min(51.f, 459.f / FMath::Max(1, Count)), High = Step - 4.f;
	for (int32 i = 0; i < Count; ++i)
	{
		const FEncounterDef& Fight = Db.Encounters[i];
		const FUnitDef* Enemy = MainEnemy(Fight);
		const bool bHere = i == GM->StageCursor;
		const float Y = Top + i * Step, Mid = Y + High * 0.5f, L = X + (bHere ? 10.f : 0.f);
		Panel(bHere ? TEXT("card_on") : TEXT("card"), L, Y, W, High, 13.f);
		Say(FString::FromInt(i + 1), L + 28.f, Mid - 14.f, bHere ? GoldColor : DimColor, 21.f, 0.5f, true);
		const float Side = High - 5.f;
		Image(TEXT("medal_red"), L + 47.f, Mid - Side * 0.5f, Side, Side);
		if (Enemy) { FaceOf(Enemy->Id, L + 51.f, Mid - Side * 0.5f + 4.f, Side - 8.f, Side - 8.f, true); }
		Image(bHere ? TEXT("rim") : TEXT("rim_red"), L + 47.f, Mid - Side * 0.5f, Side, Side);
		FString Name, Place;
		SplitName(Fight.Name, Name, Place);
		Say(Fit(Name, 210.f, 17.f, true), L + 102.f, Mid - 19.f, bHere ? White : TextColor, 17.f, 0.f, true);
		Say(Fit(Fight.bStory ? Place : FString(TEXT("Practice")), 210.f, 12.f), L + 102.f, Mid + 2.f, DimColor, 12.f);
		Say(FString::Printf(TEXT("Lv %d"), Fight.bStory ? Fight.Level : GM->FightLevel()), L + W - 18.f, Mid - 18.f, TextColor, 14.f, 1.f, true);
		Say(KindOf(Enemy), L + W - 18.f, Mid + 1.f, Enemy && Enemy->bBoss ? RedColor : Enemy && Enemy->bElite ? VioletColor : DimColor, 12.f, 1.f, true);
		if (GM->Cleared.Contains(Fight.Id)) { Say(TEXT("Cleared"), L + W - 84.f, Mid - 9.f, HPColor, 13.f, 1.f, true); }
		Zone(X, Y, W + 10.f, Step, i);
	}
	const float Under = Top + Count * Step + 8.f;
	Button(TEXT("How to play"), X, Under, 235.f, 42.f, Count, GM->StageCursor == Count);
	Button(TEXT("Quit game"), X + 245.f, Under, 235.f, 42.f, Count + 1, GM->StageCursor == Count + 1);

	// ---- The stage under the cursor. On the two buttons it stays the last one.
	if (Db.Encounters.IsValidIndex(GM->EncounterIndex))
	{
		const FEncounterDef& Fight = Db.Encounters[GM->EncounterIndex];
		const FUnitDef* Enemy = MainEnemy(Fight);
		if (Enemy) { DrawStageArt(Enemy->Id, true); }

		constexpr float PX = 560.f, PY = 478.f, PW = 692.f, PH = 206.f;
		Panel(TEXT("navy"), PX, PY, PW, PH, 24.f);
		FString Name, Place;
		SplitName(Fight.Name, Name, Place);
		const int32 Level = Fight.bStory ? Fight.Level : GM->FightLevel(), Party = FMath::Clamp(Level + GM->PartyOffset, 1, Combat::MaxLevel), Gap = Party - Level;
		Say(Fit(Name, 390.f, 25.f, true), PX + 26.f, PY + 14.f, GoldColor, 25.f, 0.f, true);
		Say(FString::Printf(TEXT("Enemy Lv %d"), Level), PX + PW - 148.f, PY + 20.f, TextColor, 14.f, 1.f, true);
		Say(FString::Printf(TEXT("Party Lv %d (%s%d)"), Party, Gap >= 0 ? TEXT("+") : TEXT(""), Gap), PX + PW - 24.f, PY + 20.f, Gap > 0 ? HPColor : Gap < 0 ? RedColor : TextColor, 14.f, 1.f, true);
		const FString About = !Fight.Intro.IsEmpty() ? Fight.Intro
			: Enemy && Enemy->bBoss ? FString(TEXT("A practice boss. It has more actions than you, so read its moves and Defend."))
			: Enemy && Enemy->bElite ? FString(TEXT("A practice elite. Find its weakness and break its Guard."))
			: FString(TEXT("A practice fight. A good place to learn the rules."));
		const TArray<FString> Lines = Wrap(About, PW - 56.f, 15.f, 2);
		for (int32 i = 0; i < Lines.Num(); ++i) { Say(Lines[i], PX + 26.f, PY + 50.f + i * 19.f, TextColor, 15.f); }
		Box(PX + 24.f, PY + 94.f, PW - 48.f, 1.f, Paint8(255, 216, 118, 0.35f));

		auto Row = [&](const TCHAR* Label, const TArray<FString>& Ids, float RX, const TCHAR* Frame)
		{
			Say(Label, RX, PY + 101.f, DimColor, 13.f, 0.f, true);
			for (int32 i = 0; i < Ids.Num(); ++i)
			{
				const float FX = RX + i * 52.f, FY = PY + 122.f;
				Panel(Frame, FX, FY, 46.f, 46.f, 14.f);
				FaceOf(Ids[i], FX + 4.f, FY + 4.f, 38.f, 38.f, false);
				const FUnitDef* Unit = Db.Units.Find(Ids[i]);
				if (Unit && FCString::Strcmp(Frame, TEXT("portrait")) == 0) { Say(Fit(Unit->Name, 52.f, 11.f), FX + 23.f, FY + 48.f, TextColor, 11.f, 0.5f); }
			}
		};
		Row(TEXT("Enemies"), Fight.Enemies, PX + 26.f, TEXT("portrait_red"));
		TArray<FString> Team = Fight.Party;
		Team.Append(Fight.Guests);
		Team.Append(Fight.Reserve);
		Row(TEXT("Your party"), Team, PX + PW - 24.f - FMath::Max(1, Team.Num()) * 52.f + 6.f, TEXT("portrait"));
	}

	Box(-Middle.X - 12.f, 703.f, 1304.f + 2.f * Middle.X, 30.f + Middle.Y, Paint8(10, 12, 28, 0.86f));
	Say(TEXT("Up / Down or mouse: choose     Enter or click: start     1-9: start that stage at once     G: enemy level (Practice only)     [ ]: party level     F5: reload the data"), 640.f, 704.f, DimColor, 12.f, 0.5f);
}

void ABattleHUD::DrawPause()
{
	GM->Zones.Reset();
	Shade(0.6f);
	const TArray<FString> Choices = GM->PauseChoices();
	const float High = Choices.Num() * 48.f + 92.f, Y = 360.f - High * 0.5f;
	Panel(TEXT("navy"), 470.f, Y, 340.f, High, 28.f);
	Ribbon(TEXT("ribbon"), 490.f, Y - 30.f, 300.f, 64.f);
	Say(TEXT("Menu"), 640.f, Y - 21.f, GoldColor, 28.f, 0.5f, true, 2.f);
	Say(Fit(GM->Battle.EncounterName, 290.f, 14.f), 640.f, Y + 38.f, DimColor, 14.f, 0.5f);
	for (int32 i = 0; i < Choices.Num(); ++i) { Button(Choices[i], 500.f, Y + 64.f + i * 48.f, 280.f, 42.f, i, i == GM->ChoiceCursor); }
}

void ABattleHUD::DrawHelp()
{
	GM->Zones.Reset();
	Zone(-Middle.X, -Middle.Y, 1280.f + 2.f * Middle.X, 720.f + 2.f * Middle.Y, 0);   // a click anywhere closes the page
	Shade(0.7f);
	Panel(TEXT("paper"), 110.f, 62.f, 1060.f, 612.f, 30.f, 48.f / 512.f, 48.f / 512.f);
	Ribbon(TEXT("ribbon"), 440.f, 26.f, 400.f, 74.f);
	Say(TEXT("How to play"), 640.f, 36.f, GoldColor, 32.f, 0.5f, true, 2.f);

	Say(TEXT("Keys"), 150.f, 116.f, PaperRed, 20.f, 0.f, true);
	static const TCHAR* Keys[][2] = {
		{ TEXT("Arrows / WASD"), TEXT("Move in menus, pick a target") }, { TEXT("Enter / Space / E"), TEXT("Confirm") }, { TEXT("Backspace / Q"), TEXT("Back") },
		{ TEXT("Mouse"), TEXT("Point, click, right click = back") }, { TEXT("M / Tab"), TEXT("Menu, back to the main menu") }, { TEXT("T"), TEXT("Auto-battle on or off") }, { TEXT("F"), TEXT("Battle speed 1x, 2x, 3x") },
		{ TEXT("R"), TEXT("Restart the stage") }, { TEXT("1 to 9"), TEXT("Jump to a stage") }, { TEXT("G"), TEXT("Enemy level (Practice only)") }, { TEXT("[ and ]"), TEXT("Party level down or up") } };
	for (int32 i = 0; i < UE_ARRAY_COUNT(Keys); ++i)
	{
		Say(Keys[i][0], 150.f, 154.f + i * 30.f, PaperInk, 15.f, 0.f, true);
		Say(Keys[i][1], 306.f, 154.f + i * 30.f, PaperInk, 15.f);
	}
	Box(560.f, 122.f, 1.f, 500.f, PaperDim);

	Say(TEXT("The rules"), 590.f, 116.f, PaperRed, 20.f, 0.f, true);
	static const TCHAR* Rules[][2] = {
		{ TEXT("Edge"), TEXT("Every action spends 1 Edge (a gold diamond). With no Edge left, your turn ends.") },
		{ TEXT("Weak or crit"), TEXT("Gives 1 flickering Edge (red), but only if you spent a gold one.") },
		{ TEXT("Bad hits"), TEXT("Dodged: lose 1 more Edge. Blocked: lose 2 more. Drained: lose all, and the target heals.") },
		{ TEXT("Repelled"), TEXT("Lose all Edge, and the hit lands on you. Test new damage types with care.") },
		{ TEXT("Guard"), TEXT("Weak hits remove shields. At 0 the enemy is Broken and takes more damage.") },
		{ TEXT("Defend"), TEXT("Half damage and an earlier next turn. If you are attacked: +1 flickering Edge.") },
		{ TEXT("Pass"), TEXT("Ends your turn and gives 1 flickering Edge to the next ally.") },
		{ TEXT("Burst"), TEXT("Costs 3 Focus (blue drops). Attack and Defend both give Focus.") },
		{ TEXT("CHARGING"), TEXT("The boss's big attack comes next. Defend, or Break it to stop it.") } };
	float Y = 154.f;
	for (const auto& Rule : Rules)
	{
		Say(Rule[0], 590.f, Y, PaperInk, 15.f, 0.f, true);
		const TArray<FString> Lines = Wrap(Rule[1], 420.f, 15.f, 3);
		for (int32 i = 0; i < Lines.Num(); ++i) { Say(Lines[i], 712.f, Y + i * 19.f, PaperInk, 15.f); }
		Y += FMath::Max(1, Lines.Num()) * 19.f + 13.f;
	}
	Say(TEXT("Enter, Backspace or a click closes this page"), 640.f, 638.f, PaperRed, 14.f, 0.5f, true);
}
