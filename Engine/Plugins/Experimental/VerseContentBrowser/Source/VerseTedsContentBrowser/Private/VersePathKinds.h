// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Queries/Conditions.h"
#include "Internationalization/Text.h"
#include "TedsVersePathRegistry.h"

namespace VerseContentBrowser
{
	/** Returns the display text of the kind of a shown Verse path row, e.g. "module" */
	inline FText GetVersePathKindText(const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle Row)
	{
		using namespace UE::Editor::DataStorage;

		switch (GetVersePathKind(DataStorage, Row).GetValueOr(EVersePathKind::Undetermined))
		{
		case EVersePathKind::Domain:
			return NSLOCTEXT("VerseContentBrowser", "DomainKind", "domain");
		case EVersePathKind::Module:
			return NSLOCTEXT("VerseContentBrowser", "ModuleKind", "module");
		case EVersePathKind::Interface:
			return NSLOCTEXT("VerseContentBrowser", "InterfaceKind", "interface");
		case EVersePathKind::Field:
			return HasVersePathFlag(DataStorage, Row, EVersePathFlag::Var).GetValueOr(false)
				? NSLOCTEXT("VerseContentBrowser", "VariableKind", "variable")
				: NSLOCTEXT("VerseContentBrowser", "ConstantKind", "constant");
		default:
			// A struct registers as a class, and the Verse content source shows no other kind
			return NSLOCTEXT("VerseContentBrowser", "ClassKind", "class");
		}
	}

	/** Returns the conditions of the Verse path rows shown as folders: the domains and the modules */
	inline UE::Editor::DataStorage::Queries::FConditions MakeFolderConditions()
	{
		using namespace UE::Editor::DataStorage;
		return MatchVersePathKind(EVersePathKind::Domain) || MatchVersePathKind(EVersePathKind::Module);
	}

	/**
	 * Returns the conditions of the Verse path rows shown as assets: the classes, the interfaces and the fields. The Verse
	 * content source hides each field with no Verse asset
	 */
	inline UE::Editor::DataStorage::Queries::FConditions MakeAssetConditions()
	{
		using namespace UE::Editor::DataStorage;
		return MatchVersePathKind(EVersePathKind::Class)
			|| MatchVersePathKind(EVersePathKind::Interface)
			|| MatchVersePathKind(EVersePathKind::Field);
	}
} // namespace VerseContentBrowser
