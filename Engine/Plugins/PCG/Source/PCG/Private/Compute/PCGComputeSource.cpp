// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PCGComputeSource.h"

#include "Compute/PCGComputeCommon.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComputeSource)

FString UPCGComputeSource::GetSource() const
{
#if WITH_EDITOR
	return Source;
#else
	ensure(false);
	return "";
#endif
}

FString UPCGComputeSource::GetVirtualPath() const
{
#if WITH_EDITOR
	FString ShaderPathName = GetPathName();
	PCGComputeHelpers::ConvertObjectPathToShaderFilePath(ShaderPathName);
	return ShaderPathName;
#else
	ensure(false);
	return "";
#endif
}

#if WITH_EDITOR
void UPCGComputeSource::SetSource(const FString& InSource)
{
	if (Source != InSource)
	{
		Modify();
		Source = InSource;
	}
}
#endif
