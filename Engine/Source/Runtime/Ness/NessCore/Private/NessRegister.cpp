// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessRegister.h"

namespace Ness
{

// Take all nodes of a list, leaving it empty, and reverse them into registration order
template<class NodeType>
static NodeType* ConsumeInOrder(NodeType*& Head)
{
	NodeType* It = Head;
	Head = nullptr;

	NodeType* Out = nullptr;
	while (It)
	{
		NodeType* Next = It->Next;
		It->Next = Out;
		Out = It;
		It = Next;
	}
	return Out;
}

// Unlink and return first node
template<class NodeType>
static NodeType* Pop(NodeType*& It)
{
	NodeType* Out = It;
	It = Out->Next;
	Out->Next = nullptr;
	return Out;
}

uint32 DrainAndBind(FStaticRegistrations& Registrations)
{
	uint32 Num = 0;

	FResidentEnum* ResidentEnums = ConsumeInOrder(Registrations.ResidentEnums);
	FUnloadableEnum* UnloadableEnums = ConsumeInOrder(Registrations.UnloadableEnums);
	FResidentStruct* ResidentStructs = ConsumeInOrder(Registrations.ResidentStructs);
	FUnloadableStruct* UnloadableStructs = ConsumeInOrder(Registrations.UnloadableStructs);

	// Enums first since struct members can use them
	for (; ResidentEnums; ++Num)
	{
		(void)Pop(ResidentEnums)->Bind();
	}

	for (; UnloadableEnums; ++Num)
	{
		FUnloadableEnum* Enum = Pop(UnloadableEnums);
		Enum->Bind = FIdOrFunc(FInnerId(Enum->Bind.AsEnumFunc()()));
	}

	for (; ResidentStructs; ++Num)
	{
		FResidentStruct* Struct = Pop(ResidentStructs);
		(void)Struct->Bind(Struct);
	}

	for (; UnloadableStructs; ++Num)
	{
		FUnloadableStruct* Struct = Pop(UnloadableStructs);
		Struct->Bind = FIdOrFunc(FInnerId(Struct->Bind.AsStructFunc()(Struct)));
	}

	// Binding must not load modules or otherwise register more enums or structs
	check(!Registrations.ResidentEnums && !Registrations.UnloadableEnums && !Registrations.ResidentStructs && !Registrations.UnloadableStructs);

	return Num;
}

} // namespace Ness
