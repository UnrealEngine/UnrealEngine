// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BindingPropertyUtils.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"

namespace UE::UAF::UncookedOnly
{
	class FAnimNodeUncookedOnlyModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			// Binding fix-ups, such as a variable rename, resolve and write the bindings inside a sub tree input's node.
			BindingPropertyUtils::FSharedStructIndirection Indirection;
			Indirection.NodeStruct = FUAFAnimNodeDescEx::StaticStruct();
			Indirection.GetNode = [](void* InStructMemory, bool bInMakeUnique) -> void*
			{
				FUAFSharedAnimNodeDescEx& Shared = *static_cast<FUAFSharedAnimNodeDescEx*>(InStructMemory);
				if (!Shared.IsSet())
				{
					// An unset node holds no binding, so there is nothing to resolve or unshare.
					return nullptr;
				}

				return bInMakeUnique ? &Shared.MakeUniqueForEdit() : const_cast<FUAFAnimNodeDescEx*>(&Shared.Get());
			};
			RegisteredStruct = FUAFSharedAnimNodeDescEx::StaticStruct();
			BindingPropertyUtils::RegisterSharedStructIndirection(RegisteredStruct, MoveTemp(Indirection));
		}

		virtual void ShutdownModule() override
		{
			BindingPropertyUtils::UnregisterSharedStructIndirection(RegisteredStruct);
		}

	private:
		const UScriptStruct* RegisteredStruct = nullptr;
	};
}

IMPLEMENT_MODULE(UE::UAF::UncookedOnly::FAnimNodeUncookedOnlyModule, UAFAnimNodeUncookedOnly);
