// Copyright Epic Games, Inc. All Rights Reserved.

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
		ResolveOrigin();
	}

	void has_origin_impl::ResolveOrigin()
	{
		ResolvedOrigin = nullptr;

		if (IsValid(Owner) == false)
		{
			return;
		}

		const FName SocketName = Owner->OriginSocketName;
		if (SocketName.IsNone())
		{
			return;
		}

		mesh_component* MeshComp = Owner->GetOwner();
		if (!MeshComp)
		{
			return;
		}

		// Validate the socket actually exists on the mesh so GetOrigin() reports false for stale/removed sockets.
		IPrimitiveComponent* Prim = MeshComp->GetPrimitiveComponentInterface();
		UMeshEntityComponentBaseImpl* Impl = Prim ? Cast<UMeshEntityComponentBaseImpl>(Prim->GetUObject()) : nullptr;
		if (!Impl || !Impl->HasSocket(SocketName))
		{
			return;
		}

		presentation_origin* Origin = NewObject<presentation_origin>(GetInstantiationOuter(), NAME_None, GetInstantiationFlags());
		Origin->InitNative(FStringToVerseString(SocketName.ToString()), MeshComp->GetEntity());
		ResolvedOrigin = Origin;
	}

	TOptional<TNonNullPtr<presentation_origin>> has_origin_impl::GetOriginImpl() const
	{
		if (IsValid(ResolvedOrigin))
		{
			return TNonNullPtr<presentation_origin>(ResolvedOrigin.Get());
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
