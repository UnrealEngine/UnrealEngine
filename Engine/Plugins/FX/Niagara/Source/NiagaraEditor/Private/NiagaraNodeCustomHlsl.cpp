// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraNodeCustomHlsl.h"

#include "NiagaraGraph.h"
#include "NiagaraHlslTranslator.h"
#include "NiagaraGraphAuthoringUtilities.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraNodeCustomHlsl)

bool UNiagaraNodeCustomHlsl::IsOfferedInGraphMenu() const
{
	// A subclass authors its body from some other source, so it is offered only while whoever compiles that registered it.
	return GetClass() == StaticClass() || FNiagaraGraphAuthoringUtilities::GetCustomCodeNodeClasses().Contains(GetClass());
}

void UNiagaraNodeCustomHlsl::SetDefaultCode()
{
	if (GetClass() == StaticClass())
	{
		SetCustomHlsl(TEXT("// Insert the body of the function here and add any inputs\r\n// and outputs by name using the add pins above.\r\n// Currently, complicated branches, for loops, switches, etc are not advised."));
	}
}

void UNiagaraNodeCustomHlsl::GetIncludeFilePaths(TArray<FNiagaraCustomHlslInclude>& OutCustomHlslIncludeFilePaths) const
{
	for (const FString& FilePath : VirtualIncludeFilePaths)
	{
		if (!FilePath.IsEmpty())
		{
			OutCustomHlslIncludeFilePaths.Add({true, FilePath});
		}
	}
	for (const auto& [FilePath] : AbsoluteIncludeFilePaths)
	{
		if (!FilePath.IsEmpty())
		{
			OutCustomHlslIncludeFilePaths.Add({false, FilePath});
		}
	}
}

void UNiagaraNodeCustomHlsl::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraNodeCustomHlsl, AbsoluteIncludeFilePaths) || PropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraNodeCustomHlsl, VirtualIncludeFilePaths))
	{
		RefreshFromExternalChanges();
		GetNiagaraGraph()->NotifyGraphNeedsRecompile();
	}
}
