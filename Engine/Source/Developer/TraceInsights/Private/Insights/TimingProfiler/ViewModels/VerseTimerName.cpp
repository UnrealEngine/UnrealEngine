// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTimerName.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SplitQualifiedVerseName(FStringView QualifiedName, FVerseNameParts& OutParts)
{
	if (QualifiedName.IsEmpty() || QualifiedName[0] != TCHAR('('))
	{
		return false;
	}

	int32 QualifierEndIndex = INDEX_NONE;
	if (!QualifiedName.FindChar(TCHAR(')'), QualifierEndIndex))
	{
		return false;
	}

	if (QualifierEndIndex < 3 || QualifiedName[QualifierEndIndex - 1] != TCHAR(':'))
	{
		return false;
	}

	const FStringView ShortName = QualifiedName.RightChop(QualifierEndIndex + 1);
	if (ShortName.IsEmpty())
	{
		return false;
	}

	int32 SignatureStartIndex = INDEX_NONE;
	if (!ShortName.FindChar(TCHAR('('), SignatureStartIndex))
	{
		SignatureStartIndex = ShortName.Len();
	}

	OutParts.ScopePath = QualifiedName.Mid(1, QualifierEndIndex - 2);
	OutParts.Function = ShortName.Left(SignatureStartIndex);
	OutParts.ShortName = ShortName;
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FStringView GetVerseTimerDisplayName(FStringView QualifiedName, EVerseTimerNameDisplayMode Mode)
{
	if (Mode == EVerseTimerNameDisplayMode::Full)
	{
		return QualifiedName;
	}

	FVerseNameParts Parts;
	if (!SplitQualifiedVerseName(QualifiedName, Parts))
	{
		return QualifiedName;
	}

	return (Mode == EVerseTimerNameDisplayMode::FunctionOnly) ? Parts.Function : Parts.ShortName;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const TCHAR* VerseTimerNameDisplayModeToString(EVerseTimerNameDisplayMode Mode)
{
	switch (Mode)
	{
		case EVerseTimerNameDisplayMode::FunctionAndSignature:
			return TEXT("FunctionAndSignature");
		case EVerseTimerNameDisplayMode::FunctionOnly:
			return TEXT("FunctionOnly");
		default:
			return TEXT("Full");
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

EVerseTimerNameDisplayMode VerseTimerNameDisplayModeFromString(FStringView Value)
{
	if (Value.Equals(TEXT("FunctionAndSignature"), ESearchCase::IgnoreCase))
	{
		return EVerseTimerNameDisplayMode::FunctionAndSignature;
	}
	if (Value.Equals(TEXT("FunctionOnly"), ESearchCase::IgnoreCase))
	{
		return EVerseTimerNameDisplayMode::FunctionOnly;
	}
	return EVerseTimerNameDisplayMode::Full;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
