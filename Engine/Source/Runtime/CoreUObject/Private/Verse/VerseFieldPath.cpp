// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/VerseFieldPath.h"

#if WITH_METADATA

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/VersePath.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

namespace UE::VersePathRegistry
{
	UE::Core::FVersePath GetFieldVersePath(const FProperty& Property)
	{
		UE::Core::FVersePath FieldPath;
		if (const FString* RecordedPath = Property.FindMetaData(::Verse::Names::GetVersePathMetaDataKey<TCHAR>()))
		{
			UE::Core::FVersePath::TryMake(FieldPath, *RecordedPath);
		}
		return FieldPath;
	}

	FPathHandle FindFieldPath(const FProperty& Property)
	{
		const FString* RecordedPath = Property.FindMetaData(::Verse::Names::GetVersePathMetaDataKey<TCHAR>());
		if (!RecordedPath)
		{
			return FPathHandle::Null;
		}

		const FVersePathRegistry& Registry = FVersePathRegistry::Get();
		const FPathHandle Handle = Registry.FindPath(UE::Core::FStrongVersePath(FStringView(*RecordedPath)));
		FPathData PathData;
		if (!Registry.TryGetPathData(Handle, PathData) || PathData.Kind != EPathKind::Data)
		{
			return FPathHandle::Null;
		}
		return Handle;
	}
}

#endif // WITH_METADATA
