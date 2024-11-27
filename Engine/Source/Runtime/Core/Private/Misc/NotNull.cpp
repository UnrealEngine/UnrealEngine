// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/NotNull.h"

#include "CoreGlobals.h"
#include "Serialization/Archive.h"

#if DO_CHECK

FORCENOINLINE void UE::Core::Private::ReportNotNullPtr()
{
	UE_LOG(LogCore, Fatal, TEXT("Null assigned to TNotNull"));
	for (;;);
}

FORCENOINLINE void UE::Core::Private::CheckLoadingNotNullPtr(FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		UE_LOG(LogCore, Fatal, TEXT("Null assigned to TNotNull while reading from archive '%s'"), *Ar.GetArchiveName());
	}
}

#endif // DO_CHECK
