// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/PreprocessorHelpers.h"
#include "Templates/Identity.h"

#define NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(Namespace) \
	namespace Namespace \
	{ \
		template <auto Storage, auto PtrToMember> \
		struct TPrivateAccess \
		{ \
			TPrivateAccess() \
			{ \
				*Storage = PtrToMember; \
			} \
			static TPrivateAccess Instance; \
		}; \
		template <auto Storage, auto PtrToMember> \
		TPrivateAccess<Storage, PtrToMember> TPrivateAccess<Storage, PtrToMember>::Instance;

#define NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END() \
	}

#define NESS_DEFINE_PRIVATE_MEMBER_PTR(Class, Member, Type) \
	TIdentity_T<UE_REMOVE_OPTIONAL_PARENS(Type)> UE_REMOVE_OPTIONAL_PARENS(Class)::* _##Member; \
	template struct TPrivateAccess<&_##Member, &UE_REMOVE_OPTIONAL_PARENS(Class)::Member>

#define NESS_DEFINE_PRIVATE_MEMBER_FUNCTION_PTR(Class, Member, Signature) \
	TIdentity_T<UE_REMOVE_OPTIONAL_PARENS(Signature)> UE_REMOVE_OPTIONAL_PARENS(Class)::* _##Member; \
	template struct TPrivateAccess<&_##Member, static_cast<TIdentity_T<UE_REMOVE_OPTIONAL_PARENS(Signature)> UE_REMOVE_OPTIONAL_PARENS(Class)::*>(&UE_REMOVE_OPTIONAL_PARENS(Class)::Member)>

