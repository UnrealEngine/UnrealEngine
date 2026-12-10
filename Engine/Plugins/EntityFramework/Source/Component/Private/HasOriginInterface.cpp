// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HasOriginInterface.h"

#include "Component.gen.h"
#include "SceneGraph.has_origin.gen.ipp"
#include "SceneGraph.has_origin_impl.gen.ipp"

#include "MeshEntityComponent.h"
#include "MeshEntityComponentBaseImpl.h"
#include "MeshEntityComponentImpl.h"
#include "MeshPart.h"
#include "PresentationOrigin.h"
#include "VerseString.h"
#include "VerseVM/VVMContentScope.h"

namespace verse
{
	HAS_ORIGIN_IMPL_IMPL();

	presentation_origin* has_origin_impl::ResolveOrigin() const
	{
		// A precaution: InitializerSelf should never leave Owner or its mesh_component null.
		// TODO: Remove this check once the ensure has stayed silent in production for a while.
		if (!ensure(Owner.Get().IsInitialized() && Owner->Owner.Get().IsInitialized()))
		{
			return nullptr;
		}

		// None until mesh_part::OnInitializedInternal reads the part's socket from the mesh asset
		const FName SocketName = Owner->OriginSocketName;
		if (SocketName.IsNone())
		{
			return nullptr;
		}

		mesh_component* MeshComp = Owner->Owner;

		// Validate the socket actually exists on the mesh so GetOrigin() reports false for stale/removed sockets.
		const FMeshEntityComponentBaseImpl* Impl = MeshComp->GetImplementationAs<FMeshEntityComponentBaseImpl>();
		if (!Impl || !Impl->HasSocket(SocketName))
		{
			return nullptr;
		}

		presentation_origin* Origin = NewObject<presentation_origin>(GetInstantiationOuter(), NAME_None, GetInstantiationFlags());
		Origin->InitNative(FStringToVerseString(SocketName.ToString()), MeshComp->GetEntity());
		return Origin;
	}

	TOptional<TNonNullPtr<presentation_origin>> has_origin_impl::GetOriginImpl() const
	{
		if (presentation_origin* Origin = ResolveOrigin(); IsValid(Origin))
		{
			return TNonNullPtr<presentation_origin>(Origin);
		}

		return {};
	}
}
