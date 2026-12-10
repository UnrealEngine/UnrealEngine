// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HeadLayout.h"

#include "Containers/StringView.h"
#include "Math/UnrealMathUtility.h"

namespace UE::TextureSynthesis
{
namespace HeadLayoutPrivate
{
const TCHAR* const SignatureHeader = TEXT("ts-head-layout-signature 1");

bool AllFinite(TConstArrayView<FVector2f> UVs)
{
	for (const FVector2f& UV : UVs)
	{
		if (!FMath::IsFinite(UV.X) || !FMath::IsFinite(UV.Y))
		{
			return false;
		}
	}
	return true;
}

/**
 * Cells of one triangle. The order of the floating-point operations matches the tool that wrote the signature files
 * under Resources/HeadLayouts, so that a reference mesh gives the stored mask here too.
 */
void RasterizeTriangle(const FVector2f* Corners, int32 MaskSize, uint8* Mask)
{
	const double N = static_cast<double>(MaskSize);
	double X[3];
	double Y[3];
	for (int32 C = 0; C < 3; ++C)
	{
		X[C] = static_cast<double>(Corners[C].X) * N;
		Y[C] = static_cast<double>(Corners[C].Y) * N;
	}
	const double XMin = FMath::Min(FMath::Min(X[0], X[1]), X[2]);
	const double XMax = FMath::Max(FMath::Max(X[0], X[1]), X[2]);
	const double YMin = FMath::Min(FMath::Min(Y[0], Y[1]), Y[2]);
	const double YMax = FMath::Max(FMath::Max(Y[0], Y[1]), Y[2]);

	// Candidate cells: floor(min) .. ceil(max) - 1. A bound on a grid line excludes the cell beyond it, so a point or an
	// axis-parallel segment on a grid line has no candidate cell. The clamp to -1 .. N + 1 keeps the conversion to int32
	// in range for UVs far outside the unit square.
	const int32 C0 = FMath::Max(0, static_cast<int32>(FMath::FloorToDouble(FMath::Max(XMin, -1.0))));
	const int32 C1 = FMath::Min(MaskSize - 1, static_cast<int32>(FMath::CeilToDouble(FMath::Min(XMax, N + 1.0))) - 1);
	const int32 R0 = FMath::Max(0, static_cast<int32>(FMath::FloorToDouble(FMath::Max(YMin, -1.0))));
	const int32 R1 = FMath::Min(MaskSize - 1, static_cast<int32>(FMath::CeilToDouble(FMath::Min(YMax, N + 1.0))) - 1);
	if (C0 > C1 || R0 > R1)
	{
		return;
	}

	// Edge normals and the projection interval of the triangle on each.
	double NormalX[3];
	double NormalY[3];
	double TriMin[3];
	double TriMax[3];
	for (int32 E = 0; E < 3; ++E)
	{
		const int32 A = E;
		const int32 B = (E + 1) % 3;
		NormalX[E] = -(Y[B] - Y[A]);
		NormalY[E] = X[B] - X[A];
		double Lo = 0.0;
		double Hi = 0.0;
		for (int32 C = 0; C < 3; ++C)
		{
			const double D = NormalX[E] * X[C] + NormalY[E] * Y[C];
			Lo = C == 0 ? D : FMath::Min(Lo, D);
			Hi = C == 0 ? D : FMath::Max(Hi, D);
		}
		TriMin[E] = Lo;
		TriMax[E] = Hi;
	}

	for (int32 Row = R0; Row <= R1; ++Row)
	{
		for (int32 Col = C0; Col <= C1; ++Col)
		{
			const double BX0 = static_cast<double>(Col);
			const double BX1 = static_cast<double>(Col + 1);
			const double BY0 = static_cast<double>(Row);
			const double BY1 = static_cast<double>(Row + 1);
			// Cell axes: the intervals must overlap with positive length.
			if (XMax <= BX0 || XMin >= BX1 || YMax <= BY0 || YMin >= BY1)
			{
				continue;
			}
			bool bSeparated = false;
			for (int32 E = 0; E < 3 && !bSeparated; ++E)
			{
				// An edge of zero length has no normal and no separating axis.
				if (NormalX[E] == 0.0 && NormalY[E] == 0.0)
				{
					continue;
				}
				const double P0 = NormalX[E] * BX0 + NormalY[E] * BY0;
				const double P1 = NormalX[E] * BX1 + NormalY[E] * BY0;
				const double P2 = NormalX[E] * BX0 + NormalY[E] * BY1;
				const double P3 = NormalX[E] * BX1 + NormalY[E] * BY1;
				const double BoxMin = FMath::Min(FMath::Min(P0, P1), FMath::Min(P2, P3));
				const double BoxMax = FMath::Max(FMath::Max(P0, P1), FMath::Max(P2, P3));
				// The closed triangle interval against the open cell interval.
				bSeparated = TriMax[E] <= BoxMin || TriMin[E] >= BoxMax;
			}
			if (!bSeparated)
			{
				Mask[static_cast<int64>(Row) * MaskSize + Col] = 1;
			}
		}
	}
}

bool IsValidSignature(const FHeadLayoutSignature& Signature)
{
	if (Signature.MaskSize < 1 || Signature.MaskSize > HeadLayoutMaxMaskSize || Signature.NumTriangles < 1)
	{
		return false;
	}
	if (Signature.Occupancy.Num() != Signature.MaskSize * Signature.MaskSize)
	{
		return false;
	}
	for (const uint8 Value : Signature.Occupancy)
	{
		if (Value > 1)
		{
			return false;
		}
	}
	return FMath::IsFinite(Signature.WindingShare) && Signature.WindingShare >= 0.0 && Signature.WindingShare <= 1.0;
}

/** Splits the file into lines without their LF or CRLF. */
struct FLineReader
{
	const ANSICHAR* Cursor = nullptr;
	const ANSICHAR* End = nullptr;
	int32 LineNumber = 0;

	bool Next(FAnsiStringView& OutLine)
	{
		if (Cursor >= End)
		{
			return false;
		}
		const ANSICHAR* Start = Cursor;
		while (Cursor < End && *Cursor != '\n')
		{
			++Cursor;
		}
		const ANSICHAR* Stop = Cursor;
		if (Cursor < End)
		{
			++Cursor;
		}
		if (Stop > Start && Stop[-1] == '\r')
		{
			--Stop;
		}
		OutLine = FAnsiStringView(Start, static_cast<int32>(Stop - Start));
		++LineNumber;
		return true;
	}
};

bool ParseNonNegativeInt(FAnsiStringView Text, int32& Out)
{
	if (Text.Len() == 0 || Text.Len() > 9)
	{
		return false;
	}
	int32 Value = 0;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		const ANSICHAR C = Text[Index];
		if (C < '0' || C > '9')
		{
			return false;
		}
		Value = Value * 10 + (C - '0');
	}
	Out = Value;
	return true;
}

/** Digits, optionally a point and digits. Enough for winding_share, which lies in 0..1. Locale-independent. */
bool ParseNonNegativeDecimal(FAnsiStringView Text, double& Out)
{
	if (Text.Len() == 0 || Text.Len() > 32)
	{
		return false;
	}
	double Whole = 0.0;
	double Fraction = 0.0;
	double Scale = 1.0;
	bool bSeenPoint = false;
	int32 Digits = 0;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		const ANSICHAR C = Text[Index];
		if (C == '.' && !bSeenPoint)
		{
			bSeenPoint = true;
			continue;
		}
		if (C < '0' || C > '9')
		{
			return false;
		}
		++Digits;
		if (bSeenPoint)
		{
			Scale /= 10.0;
			Fraction += (C - '0') * Scale;
		}
		else
		{
			Whole = Whole * 10.0 + (C - '0');
		}
	}
	if (Digits == 0)
	{
		return false;
	}
	Out = Whole + Fraction;
	return true;
}

FString ToFString(FAnsiStringView Text)
{
	return FString::ConstructFromPtrSize(Text.GetData(), Text.Len());
}

bool LayoutFromName(FAnsiStringView Name, EDetectedHeadLayout& OutLayout)
{
	if (Name.Equals("FNv1"))
	{
		OutLayout = EDetectedHeadLayout::FNv1;
		return true;
	}
	if (Name.Equals("FNv2"))
	{
		OutLayout = EDetectedHeadLayout::FNv2;
		return true;
	}
	return false;
}

bool Fail(int32 LineNumber, const FString& Message, FString& OutError)
{
	OutError = LineNumber > 0 ? FString::Printf(TEXT("line %d: %s"), LineNumber, *Message) : Message;
	return false;
}
}

bool RasterizeUVOccupancy(TConstArrayView<FVector2f> UVs, int32 MaskSize, TArray<uint8>& OutMask)
{
	using namespace HeadLayoutPrivate;
	OutMask.Reset();
	if (MaskSize < 1 || MaskSize > HeadLayoutMaxMaskSize || UVs.Num() % 3 != 0 || !AllFinite(UVs))
	{
		return false;
	}
	OutMask.SetNumZeroed(MaskSize * MaskSize);
	const int32 NumTriangles = UVs.Num() / 3;
	for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
	{
		RasterizeTriangle(UVs.GetData() + static_cast<int64>(Triangle) * 3, MaskSize, OutMask.GetData());
	}
	return true;
}

double UVWindingShare(TConstArrayView<FVector2f> UVs)
{
	const int32 NumTriangles = UVs.Num() / 3;
	if (NumTriangles < 1)
	{
		return 0.5;
	}
	double Positive = 0.0;
	double Total = 0.0;
	for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
	{
		const FVector2f* C = UVs.GetData() + static_cast<int64>(Triangle) * 3;
		const double AX = C[0].X;
		const double AY = C[0].Y;
		const double BX = C[1].X;
		const double BY = C[1].Y;
		const double CX = C[2].X;
		const double CY = C[2].Y;
		const double Area2 = (BX - AX) * (CY - AY) - (CX - AX) * (BY - AY);
		if (Area2 > 0.0)
		{
			Positive += Area2;
		}
		Total += FMath::Abs(Area2);
	}
	return Total > 0.0 ? Positive / Total : 0.5;
}

int32 CountOccupiedCells(TConstArrayView<uint8> Mask)
{
	int32 Count = 0;
	for (const uint8 Value : Mask)
	{
		Count += Value != 0 ? 1 : 0;
	}
	return Count;
}

double OccupancyOverlap(TConstArrayView<uint8> A, TConstArrayView<uint8> B)
{
	if (A.Num() != B.Num())
	{
		return 0.0;
	}
	int64 Intersection = 0;
	int64 Union = 0;
	for (int32 Index = 0; Index < A.Num(); ++Index)
	{
		const bool bInA = A[Index] != 0;
		const bool bInB = B[Index] != 0;
		Intersection += (bInA && bInB) ? 1 : 0;
		Union += (bInA || bInB) ? 1 : 0;
	}
	return Union > 0 ? static_cast<double>(Intersection) / static_cast<double>(Union) : 0.0;
}

bool MakeHeadLayoutSignature(TConstArrayView<FVector2f> UVs, int32 MaskSize, FHeadLayoutSignature& Out)
{
	Out = FHeadLayoutSignature();
	if (UVs.Num() < 3 || !RasterizeUVOccupancy(UVs, MaskSize, Out.Occupancy))
	{
		Out = FHeadLayoutSignature();
		return false;
	}
	Out.MaskSize = MaskSize;
	Out.NumTriangles = UVs.Num() / 3;
	Out.WindingShare = UVWindingShare(UVs);
	return true;
}

FHeadLayoutMatch DetectHeadLayout(TConstArrayView<FVector2f> UVs, TConstArrayView<FHeadLayoutSignature> Known,
								  TConstArrayView<EDetectedHeadLayout> KnownLayouts, const FHeadLayoutThresholds& Thresholds)
{
	using namespace HeadLayoutPrivate;
	FHeadLayoutMatch Match;
	const int32 NumTriangles = UVs.Num() / 3;
	Match.NumTriangles = NumTriangles;
	if (Known.IsEmpty() || Known.Num() != KnownLayouts.Num())
	{
		Match.Status = EHeadLayoutStatus::InvalidSignatures;
		return Match;
	}
	for (int32 Index = 0; Index < Known.Num(); ++Index)
	{
		if (KnownLayouts[Index] == EDetectedHeadLayout::Unknown || !IsValidSignature(Known[Index]))
		{
			Match.Status = EHeadLayoutStatus::InvalidSignatures;
			return Match;
		}
	}
	if (NumTriangles < 1)
	{
		Match.Status = EHeadLayoutStatus::NoTriangles;
		return Match;
	}
	if (UVs.Num() % 3 != 0 || !AllFinite(UVs))
	{
		Match.Status = EHeadLayoutStatus::InvalidUV;
		return Match;
	}

	// Overlap with every signature. The mask is rasterized again only when the mask size changes.
	TArray<double, TInlineAllocator<4>> Overlaps;
	Overlaps.SetNumZeroed(Known.Num());
	TArray<uint8> Mask;
	int32 MaskSize = 0;
	int32 BestIndex = 0;
	int32 BestOccupied = 0;
	for (int32 Index = 0; Index < Known.Num(); ++Index)
	{
		if (Known[Index].MaskSize != MaskSize)
		{
			MaskSize = Known[Index].MaskSize;
			RasterizeUVOccupancy(UVs, MaskSize, Mask);
		}
		Overlaps[Index] = OccupancyOverlap(Mask, Known[Index].Occupancy);
		if (Index == 0 || Overlaps[Index] > Overlaps[BestIndex])
		{
			BestIndex = Index;
			BestOccupied = CountOccupiedCells(Mask);
		}
	}
	const EDetectedHeadLayout BestLayout = KnownLayouts[BestIndex];
	double Second = 0.0;
	for (int32 Index = 0; Index < Known.Num(); ++Index)
	{
		if (KnownLayouts[Index] != BestLayout)
		{
			Second = FMath::Max(Second, Overlaps[Index]);
		}
	}
	Match.OverlapBest = Overlaps[BestIndex];
	Match.OverlapSecond = Second;
	Match.BestCandidate = BestLayout;
	Match.OccupiedCells = BestOccupied;
	Match.WindingShare = UVWindingShare(UVs);

	const FHeadLayoutSignature& Reference = Known[BestIndex];
	if (Match.OverlapBest < Thresholds.MinOverlap)
	{
		Match.Status = EHeadLayoutStatus::BelowThreshold;
	}
	else if (Match.OverlapBest - Match.OverlapSecond < Thresholds.MinMargin)
	{
		Match.Status = EHeadLayoutStatus::Ambiguous;
	}
	else if (static_cast<double>(NumTriangles) < Thresholds.MinTriangleRatio * static_cast<double>(Reference.NumTriangles))
	{
		Match.Status = EHeadLayoutStatus::TooFewTriangles;
	}
	else if (FMath::Abs(Match.WindingShare - Reference.WindingShare) > Thresholds.MaxWindingDifference)
	{
		Match.Status = EHeadLayoutStatus::MirroredUV;
	}
	else
	{
		Match.Status = EHeadLayoutStatus::Ok;
		Match.Layout = BestLayout;
	}
	return Match;
}

bool ParseHeadLayoutSignature(TConstArrayView<uint8> FileBytes, FHeadLayoutSignature& Out, EDetectedHeadLayout& OutLayout,
							  FString& OutError)
{
	using namespace HeadLayoutPrivate;
	Out = FHeadLayoutSignature();
	OutLayout = EDetectedHeadLayout::Unknown;
	OutError.Reset();
	if (FileBytes.IsEmpty())
	{
		return Fail(0, TEXT("empty signature file"), OutError);
	}
	FLineReader Reader;
	Reader.Cursor = reinterpret_cast<const ANSICHAR*>(FileBytes.GetData());
	Reader.End = Reader.Cursor + FileBytes.Num();
	FAnsiStringView Line;

	if (!Reader.Next(Line) || !Line.Equals(SignatureHeader))
	{
		return Fail(Reader.LineNumber, FString::Printf(TEXT("the header is \"%s\"; expected \"%s\" (format ids use the prefix ts-)"),
			*FString(Line), SignatureHeader), OutError);
	}

	bool bHasName = false;
	bool bHasMaskSize = false;
	bool bHasTriangles = false;
	bool bHasWinding = false;
	bool bHasOccupied = false;
	bool bHasSource = false;
	bool bHasSourceSha = false;
	int32 OccupiedCells = 0;
	EDetectedHeadLayout Layout = EDetectedHeadLayout::Unknown;
	for (;;)
	{
		if (!Reader.Next(Line))
		{
			return Fail(0, TEXT("the file ends before the line \"rows\""), OutError);
		}
		if (Line.Equals("rows"))
		{
			break;
		}
		int32 Space = INDEX_NONE;
		if (!Line.FindChar(' ', Space) || Space == 0)
		{
			return Fail(Reader.LineNumber, TEXT("expected \"key value\""), OutError);
		}
		const FAnsiStringView Key = Line.Left(Space);
		const FAnsiStringView Value = Line.RightChop(Space + 1);
		bool* bSeen = nullptr;
		bool bOk = true;
		if (Key.Equals("name"))
		{
			bSeen = &bHasName;
			bOk = LayoutFromName(Value, Layout);
		}
		else if (Key.Equals("mask_size"))
		{
			bSeen = &bHasMaskSize;
			bOk = ParseNonNegativeInt(Value, Out.MaskSize) && Out.MaskSize >= 1 && Out.MaskSize <= HeadLayoutMaxMaskSize;
		}
		else if (Key.Equals("num_triangles"))
		{
			bSeen = &bHasTriangles;
			bOk = ParseNonNegativeInt(Value, Out.NumTriangles) && Out.NumTriangles >= 1;
		}
		else if (Key.Equals("winding_share"))
		{
			bSeen = &bHasWinding;
			bOk = ParseNonNegativeDecimal(Value, Out.WindingShare) && Out.WindingShare <= 1.0;
		}
		else if (Key.Equals("occupied_cells"))
		{
			bSeen = &bHasOccupied;
			bOk = ParseNonNegativeInt(Value, OccupiedCells);
		}
		else if (Key.Equals("source"))
		{
			bSeen = &bHasSource;
		}
		else if (Key.Equals("source_sha256"))
		{
			bSeen = &bHasSourceSha;
		}
		else
		{
			return Fail(Reader.LineNumber, FString::Printf(TEXT("unknown key \"%s\""), *ToFString(Key)), OutError);
		}
		if (*bSeen)
		{
			return Fail(Reader.LineNumber, FString::Printf(TEXT("the key \"%s\" appears twice"), *ToFString(Key)), OutError);
		}
		*bSeen = true;
		if (!bOk)
		{
			return Fail(Reader.LineNumber, FString::Printf(TEXT("invalid value for \"%s\": \"%s\""), *ToFString(Key), *ToFString(Value)),
						OutError);
		}
	}
	if (!bHasName || !bHasMaskSize || !bHasTriangles || !bHasWinding || !bHasOccupied)
	{
		return Fail(0, TEXT("a required key is missing (name, mask_size, num_triangles, winding_share, occupied_cells)"), OutError);
	}

	const int32 N = Out.MaskSize;
	Out.Occupancy.SetNumZeroed(N * N);
	for (int32 Row = 0; Row < N; ++Row)
	{
		if (!Reader.Next(Line))
		{
			return Fail(0, TEXT("the file ends inside the rows"), OutError);
		}
		if (Line.Len() != N)
		{
			return Fail(Reader.LineNumber, TEXT("a row must have mask_size characters"), OutError);
		}
		for (int32 Col = 0; Col < N; ++Col)
		{
			const ANSICHAR C = Line[Col];
			if (C != 'X' && C != '.')
			{
				return Fail(Reader.LineNumber, TEXT("a row may hold only X and ."), OutError);
			}
			Out.Occupancy[Row * N + Col] = C == 'X' ? 1 : 0;
		}
	}
	if (!Reader.Next(Line) || !Line.Equals("end"))
	{
		return Fail(Reader.LineNumber, TEXT("expected the line \"end\" after the rows"), OutError);
	}
	while (Reader.Next(Line))
	{
		if (Line.Len() != 0)
		{
			return Fail(Reader.LineNumber, TEXT("text after the line \"end\""), OutError);
		}
	}
	if (CountOccupiedCells(Out.Occupancy) != OccupiedCells)
	{
		return Fail(0, TEXT("occupied_cells does not match the number of X cells"), OutError);
	}
	OutLayout = Layout;
	return true;
}

FString FormatHeadLayoutSignature(EDetectedHeadLayout Layout, const FHeadLayoutSignature& Signature, const FString& Source,
								  const FString& SourceSha256)
{
	using namespace HeadLayoutPrivate;
	FString Text;
	Text += FString::Printf(TEXT("%s\n"), SignatureHeader);
	Text += FString::Printf(TEXT("name %s\n"), LexToString(Layout));
	Text += FString::Printf(TEXT("mask_size %d\nnum_triangles %d\nwinding_share %.6f\noccupied_cells %d\n"), Signature.MaskSize,
							Signature.NumTriangles, Signature.WindingShare, CountOccupiedCells(Signature.Occupancy));
	Text += FString::Printf(TEXT("source %s\nsource_sha256 %s\nrows\n"), *Source, *SourceSha256);
	const int32 N = FMath::Max(0, Signature.MaskSize);
	for (int32 Row = 0; Row < N; ++Row)
	{
		for (int32 Col = 0; Col < N; ++Col)
		{
			const int32 Index = Row * N + Col;
			Text.AppendChar(Signature.Occupancy.IsValidIndex(Index) && Signature.Occupancy[Index] != 0 ? TEXT('X') : TEXT('.'));
		}
		Text.AppendChar(TEXT('\n'));
	}
	Text += TEXT("end\n");
	return Text;
}

const TCHAR* LexToString(EDetectedHeadLayout Layout)
{
	switch (Layout)
	{
	case EDetectedHeadLayout::FNv1:
		return TEXT("FNv1");
	case EDetectedHeadLayout::FNv2:
		return TEXT("FNv2");
	default:
		return TEXT("Unknown");
	}
}

const TCHAR* LexToString(EHeadLayoutStatus Status)
{
	switch (Status)
	{
	case EHeadLayoutStatus::Ok:
		return TEXT("Ok");
	case EHeadLayoutStatus::NoTriangles:
		return TEXT("NoTriangles");
	case EHeadLayoutStatus::InvalidUV:
		return TEXT("InvalidUV");
	case EHeadLayoutStatus::InvalidSignatures:
		return TEXT("InvalidSignatures");
	case EHeadLayoutStatus::BelowThreshold:
		return TEXT("BelowThreshold");
	case EHeadLayoutStatus::Ambiguous:
		return TEXT("Ambiguous");
	case EHeadLayoutStatus::TooFewTriangles:
		return TEXT("TooFewTriangles");
	case EHeadLayoutStatus::MirroredUV:
		return TEXT("MirroredUV");
	}
	return TEXT("Unknown");
}
}
