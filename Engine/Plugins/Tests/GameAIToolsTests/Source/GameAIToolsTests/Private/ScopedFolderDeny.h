// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace UE::GameAIToolsTests
{
	/** Denies a folder in a folder permission list for the lifetime of this object. */
	class FScopedFolderDeny
	{
	public:
		FScopedFolderDeny(const TSharedRef<FPathPermissionList>& InPermissions, const FString& Folder)
			: Permissions(InPermissions)
			, Owner(*FGuid::NewGuid().ToString())
		{
			Permissions->AddDenyListItem(Owner, Folder);
		}

		~FScopedFolderDeny()
		{
			Permissions->UnregisterOwner(Owner);
		}

		UE_NONCOPYABLE(FScopedFolderDeny);

	private:
		TSharedRef<FPathPermissionList> Permissions;
		FName Owner;
	};
}
