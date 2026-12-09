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

	void has_origin_impl::OnInitializedInternal(TNonNullPtr<mesh_part> InOwner)
	{
		Owner = InOwner;
	}

	presentation_origin* has_origin_impl::ResolveOrigin() const
	{
		if (IsValid(Owner) == false)
		{
			return nullptr;
		}

		const FName SocketName = Owner->OriginSocketName;
		if (SocketName.IsNone())
		{
			return nullptr;
		}

		mesh_component* MeshComp = Owner->GetOwner();
		if (!MeshComp)
		{
			return nullptr;
		}

		// Validate the socket actually exists on the mesh so GetOrigin() reports false for stale/removed sockets.
		FMeshEntityComponentImpl* Impl = MeshComp->GetImplementationAs<FMeshEntityComponentImpl>();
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

	TObjectPtr<mesh_part> has_origin_impl::GetOwner()
	{
		return Owner;
	}

	const TObjectPtr<mesh_part> has_origin_impl::GetOwner() const
	{
		return Owner;
	}
}
