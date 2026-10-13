// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"

class FProperty;
class IStateTreeEditorPropertyBindingsOwner;
struct FStateTreePropertyPathBinding;
struct FStateTreeBindableStructDesc;

namespace UE::StateTree::Editor::Bindings::Private
{

/** Borrowed reflected data for a source already identified in the target's accessible scope. */
struct FBindingSourceData
{
	const FStateTreeBindableStructDesc& Descriptor;
	TConstArrayView<const FProperty*> Properties;
	bool bIsFunctionTemplate = false;
	bool bIsAccessibleForPropertyRef = false;
};

/** Checks source restrictions without resolving paths or accessing editor UI state. */
[[nodiscard]] bool CanUseSource(const FBindingSourceData& InSource, const FProperty& InTarget, bool bIsOutput);

/** Checks whole-struct compatibility, including whether a task-completion condition is required. */
[[nodiscard]] bool CanBindToWholeSource(const FStateTreeBindableStructDesc& InSource, const FProperty& InTarget, bool bIsOutput, bool bTaskCompletion);

/** Commits after validation, including promotion's prospective-source validation. The owner must have a binding collection. */
void ApplyValidatedBinding(IStateTreeEditorPropertyBindingsOwner& InEditorData, const FStateTreePropertyPathBinding& InBinding);

}
