// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Framework/TypedElementQueryContextImplementation.h"
#include "TypedElementDatabaseEnvironment.h"

class FName;
class UScriptStruct;

namespace UE::Editor::DataStorage::Queries
{
	/**
	 * Implementation for the DynamicColumnInfo context capability.
	 * This provides read access to the dynamic columns in order to retrieve information about them from any thread.
	 * This class provides an implementation block and is not meant to be directly used but should be inherited from
	 * by a class that's compatible with TQueryContextImpl.
	 */
	class FDynamicColumnInfoContextCapability : public DynamicColumnInfo, public IQueryEnvironmentRetrieval
	{
	public:
		virtual ~FDynamicColumnInfoContextCapability() override = default;

		virtual const UScriptStruct* FindDynamicColumnType(const UScriptStruct& TemplateType, const FName& Identifier) const override;
		virtual void ForEachDynamicColumnType(
			const UScriptStruct& Template, TFunctionRef<void(const UScriptStruct& Type)> Callback) const override;
	};
} // namespace UE::Editor::DataStorage::Queries
