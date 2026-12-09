// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class UClass;
class UEntityPrefab;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

/**
 * The prefab editor's Class Settings panel: the prefab's name and superclass, and its class's Verse Access and Construct Access with
 * their scope grants.
 */
class SEntityPrefabClassSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEntityPrefabClassSettings)
		: _Storage(nullptr)
		, _bEditingEnabled(false)
		{
		}

		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, Storage)
		/** The prefab being edited. Null for a cooked prefab, whose generated class is passed instead. */
		SLATE_ARGUMENT(TWeakObjectPtr<UEntityPrefab>, Prefab)
		SLATE_ARGUMENT(TWeakObjectPtr<UClass>, GeneratedClass)
		/** False for a view-only prefab: its Verse row is only looked up, never created. */
		SLATE_ARGUMENT(bool, bEditingEnabled)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	/** The prefab's generated class, read from the prefab while it's alive, as it can be replaced; else the one passed in for a cooked prefab. */
	UClass* GetGeneratedClass() const;

	FText GetPrefabName() const;
	FText GetPrefabSuperclassName() const;
	void OpenSuperclassInPrefabEditor() const;
	bool CanOpenSuperclassInPrefabEditor() const;

	/** The TEDS Verse path row of the prefab's generated class, or InvalidRowHandle if it can't be resolved. */
	UE::Editor::DataStorage::RowHandle GetVerseRowForPrefab() const;

	/** True when Row has a constructor access column. Gates the Construct Access scope grants row. */
	bool RowHasConstructorAccess(UE::Editor::DataStorage::RowHandle Row) const;

	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
	TWeakObjectPtr<UEntityPrefab> WeakPrefab;
	TWeakObjectPtr<UClass> WeakGeneratedClass;
	bool bEditingEnabled = false;
};
