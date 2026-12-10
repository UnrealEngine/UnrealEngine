// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

////////////////////////////////////////////////////////////////////////////////////////////////
// Temporary private UE_CUSTOM_BIND_MEMBERS helpers

#define _NESS_MEMBER_ID(N, NS, T, M) Ids::IndexMember(#M),

#define _NESS_CUSTOM_BIND_MEMBERS(N, ...) \
	struct M { enum : uint16 { __VA_ARGS__ }; }; \
	inline static constexpr int NumMembers = N; \
	const TStaticArray<FMemberId, NumMembers> MemberIds = { _NESS_EXPAND(_NESS_REFLECT_THINGS(N, _NESS_MEMBER_ID, _, _, __VA_ARGS__)) };

// Temporary UE_CUSTOM_BIND_MEMBERS macro that eliminates the manual hassle of 
// of sizing arrays, indexing names and keeping track of indices when modifying custom bindings.
// Todo: Handle Name-Spec pairs and interleaving of custom members with schema members.
#define UE_CUSTOM_BIND_MEMBERS(T, ...) \
	using Type = T; \
	using Ids = FIds; \
	_NESS_CUSTOM_BIND_MEMBERS(_NESS_NUM_ARGS(__VA_ARGS__), __VA_ARGS__) \
