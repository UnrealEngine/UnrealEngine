// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceSceneGraph.gen.h"
#include "HAL/IConsoleManager.h"
#include "IVersePredictsModule.h"
#include "VerseString.h"
#include "VerseValue.h"
#include "VerseVM/VVMVerseClass.h"

DEFINE_LOG_CATEGORY_STATIC(LogCadencePredictsVars, Log, All);

namespace UE::CadenceSceneGraph::Private
{
	static TAutoConsoleVariable<bool> CVarLogPredictsDirty(
		TEXT("cadence.SceneGraph.LogPredictsDirty"),
		false,
		TEXT("Log every MarkPredictsVarDirty / MarkPredictsVarsDirty call."));

	/** The object if it is a Verse class instance, the only kind with <predicts> vars, else null. */
	static UObject* ToVerseObject(const FVerseValue& Object)
	{
		UObject* AsObject = Object.IsUObject() ? Object.AsUObjectChecked().Get() : nullptr;
		return (AsObject != nullptr && Cast<UVerseClass>(AsObject->GetClass()) != nullptr) ? AsObject : nullptr;
	}

	/** Warns once per class and name, since a typo would otherwise look like a desync. */
	static void WarnUnknownVar(const UObject& Object, const verse::string& VarName)
	{
		static TSet<FString> Warned;
		const FString Key = FString::Printf(TEXT("%s.%s"), *Object.GetClass()->GetPathName(), *VerseStringToFString(VarName));
		if (!Warned.Contains(Key))
		{
			Warned.Add(Key);
			UE_LOGF(LogCadencePredictsVars, Warning, "MarkPredictsVarDirty: '%ls' is not a <predicts> var of %ls; nothing is marked.",
				*VerseStringToFString(VarName), *Object.GetClass()->GetName());
		}
	}
}

namespace verse
{
	void Cadence::MarkPredictsVarDirty(FVerseValue const& Object, verse::string const& VarName)
	{
		using namespace UE::CadenceSceneGraph::Private;

		UObject* VerseObject = ToVerseObject(Object);
		if (VerseObject == nullptr)
		{
			return;
		}

		/** VersePredicts marks any name it is given, and the serializer cannot send a field the class does not have. */
		const UVerseClass* VerseClass = CastChecked<UVerseClass>(VerseObject->GetClass());
		const FAnsiString VarNameAnsi{StringCast<ANSICHAR>(*VarName).Get()};
		if (VerseClass->FindPredictsVar(VarNameAnsi) == nullptr)
		{
			WarnUnknownVar(*VerseObject, VarName);
			return;
		}

		UE_CLOGF(CVarLogPredictsDirty.GetValueOnGameThread(), LogCadencePredictsVars, Log, "MarkPredictsVarDirty %ls.%ls",
			*VerseObject->GetName(), *VerseStringToFString(VarName));
		VersePredicts().ServerMarkObjectFieldDirty(VerseObject, VarName);
	}

	void Cadence::MarkPredictsVarsDirty(FVerseValue const& Object)
	{
		using namespace UE::CadenceSceneGraph::Private;

		UObject* VerseObject = ToVerseObject(Object);
		if (VerseObject == nullptr)
		{
			return;
		}

		UE_CLOGF(CVarLogPredictsDirty.GetValueOnGameThread(), LogCadencePredictsVars, Log, "MarkPredictsVarsDirty %ls", *VerseObject->GetName());

		/** PredictsVars holds each class's own vars, so walk the hierarchy. ServerMarkObjectFieldDirty skips @predicts_extern vars itself. */
		const UVerseClass* VerseClass = CastChecked<UVerseClass>(VerseObject->GetClass());
		VerseClass->ForEachClassInHierarchy([VerseObject](const UVerseClass* Class)
		{
			for (const TPair<FAnsiString, FPredictsVarInfo>& Var : Class->PredictsVars)
			{
				VersePredicts().ServerMarkObjectFieldDirty(VerseObject, FStringToVerseString(FString(*Var.Key)));
			}
			return true;
		});
	}
}
