// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimTree.h"

namespace UE::UAF
{
	
#if WITH_EDITORONLY_DATA
void UUAFAnimTree::SetEditorData(UObject* InEditorData)
{
	EditorData = InEditorData;
}
#endif
	
}
