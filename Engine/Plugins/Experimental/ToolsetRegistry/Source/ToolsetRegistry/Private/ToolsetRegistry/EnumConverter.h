// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolsetJsonConverter.h"

namespace UE::ToolsetRegistry
{
	/**
	 * Validates enum properties on import. Without a converter, enum properties fall through to
	 * FJsonObjectConverter, whose numeric path writes the raw integer to the enum with no range
	 * check (only the name-string path validates) -- so an agent could pass e.g. 7 for a two-value
	 * enum and drive a tool's switch into an undefined case and crash the editor.
	 *
	 * A plain enum rejects an out-of-range number or an unknown name string with a clear error. A
	 * bitmask enum is validated as a bitfield instead: any combination of defined flags is accepted
	 * and only undefined bits are rejected. UENUM(Flags) is recognized in every build; the editor-
	 * only UENUM(meta=(Bitflags)) is recognized in editor builds, and in non-editor a non-Flags enum
	 * is left to the default importer (without the metadata it can't be told apart from a plain enum).
	 *
	 * A value may be given as a number, an enumerator name, or (as a fallback) an editor-facing
	 * DisplayName; for a UENUM(Flags) enum a combination is also accepted on import and emitted on
	 * export in the engine's "A | B" bitfield form (matching editor copy-paste), which the default
	 * JSON path does not round-trip. The schema's enum values stay the authored identifiers; the
	 * schema generator separately advertises meaningfully-different DisplayNames in the description,
	 * which is why this converter accepts a DisplayName on import.
	 *
	 * Enumerators marked UMETA(Hidden) are excluded from the schema's advertised value list (and its
	 * description) and rejected on import, so the agent is never offered a value that isn't user-
	 * selectable. Hidden is editor-only metadata, so this filtering only applies in editor builds; in
	 * non-editor a hidden enumerator is indistinguishable from a plain one and is left settable.
	 */
	class FToolsetEnumConverter : public FToolsetJsonConverter
	{
	public:
		virtual FString GetName() const override;

		virtual bool CanConvertProperty(TNotNull<const FProperty*> Property) override;

		virtual TSharedPtr<FJsonObject> PropertyToJsonSchema(
			TNotNull<const FProperty*> Property) override;

		virtual TSharedPtr<FJsonValue> PropertyToDefault(
			TNotNull<const FProperty*> Property, const FString& DefaultString) override;

		virtual TSharedPtr<FJsonValue> PropertyToJsonData(
			TNotNull<FProperty*> Property, const void* Value) override;

		virtual bool JsonDataToProperty(
			const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
			void* OutValue, const FToolsetJsonImportContext& Context) override;
	};
}
