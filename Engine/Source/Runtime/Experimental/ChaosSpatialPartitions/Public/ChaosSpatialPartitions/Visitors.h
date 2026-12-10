// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosSpatialPartitions/Common.h"
#include "ChaosSpatialPartitions/QueryData.h"

UE_EXPERIMENTAL(5.8, "The new spatial partition module is experimental")
namespace Chaos::SpatialPartition
{
	enum class EVisitResult { Continue, Stop };

	class FOverlapVisitor
	{
	public:
		typedef EVisitResult(*FCallbackType)(void* CallbackData, const FUserDataType& UserData, FOverlapQueryRuntimeData& QueryData);

		CHAOSSPATIALPARTITIONS_API FOverlapVisitor(FCallbackType Callback, void* CallbackData);

		CHAOSSPATIALPARTITIONS_API EVisitResult Visit(const FUserDataType& UserData, FOverlapQueryRuntimeData& QueryRuntimeData);

	private:
		FCallbackType Callback = nullptr;
		void* CallbackData = nullptr;
	};

	class FRaycastVisitor
	{
	public:
		typedef EVisitResult(*FCallbackType)(void* CallbackData, const FUserDataType& UserData, FRaycastQueryRuntimeData& QueryData);

		CHAOSSPATIALPARTITIONS_API FRaycastVisitor(FCallbackType Callback, void* CallbackData);

		CHAOSSPATIALPARTITIONS_API EVisitResult Visit(const FUserDataType& UserData, FRaycastQueryRuntimeData& QueryRuntimeData);

	private:
		FCallbackType Callback = nullptr;
		void* CallbackData = nullptr;
	};

	class FSweepVisitor
	{
	public:
		typedef EVisitResult(*FCallbackType)(void* CallbackData, const FUserDataType& UserData, FSweepQueryRuntimeData& QueryData);

		CHAOSSPATIALPARTITIONS_API FSweepVisitor(FCallbackType Callback, void* CallbackData);

		CHAOSSPATIALPARTITIONS_API EVisitResult Visit(const FUserDataType& UserData, FSweepQueryRuntimeData& QueryRuntimeData);

	private:
		FCallbackType Callback = nullptr;
		void* CallbackData = nullptr;
	};

	class FSelfQueryVisitor
	{
	public:
		typedef void(*FCallbackType)(void* CallbackData, const FUserDataType& UserData0, const FUserDataType& UserData1);

		CHAOSSPATIALPARTITIONS_API FSelfQueryVisitor(FCallbackType Callback, void* CallbackData);

		CHAOSSPATIALPARTITIONS_API void Visit(const FUserDataType& UserData0, const FUserDataType& UserData1);

	private:
		FCallbackType Callback = nullptr;
		void* CallbackData = nullptr;
	};

	// Adapters to make it easier to take a class. These wrap a class that has a Visit method with the same signature as the
	// underlying visitor type, and build the underlying visitor with a callback into it. The wrapped visitor must outlive the adapter.
	// TODO: Investigate some kind of a concept.
	template <typename VisitorType, typename InternalVisitorType, typename QueryRuntimeDataType>
	struct TVisitorAdapter
	{
		using FInternalVisitor = InternalVisitorType;

		explicit TVisitorAdapter(VisitorType& Visitor)
			: InternalVisitor(&Callback, &Visitor)
		{
		}

		// This implicit operator allows the user to pass in the adapter directly.
		operator InternalVisitorType& ()
		{
			return InternalVisitor;
		}

	private:
		static EVisitResult Callback(void* CallbackData, const FUserDataType& UserData, QueryRuntimeDataType& QueryData)
		{
			VisitorType* Visitor = static_cast<VisitorType*>(CallbackData);
			return Visitor->Visit(UserData, QueryData);
		}

		InternalVisitorType InternalVisitor;
	};

	template <typename VisitorType>
	using TOverlapVisitorAdapter = TVisitorAdapter<VisitorType, FOverlapVisitor, FOverlapQueryRuntimeData>;

	template <typename VisitorType>
	using TRaycastVisitorAdapter = TVisitorAdapter<VisitorType, FRaycastVisitor, FRaycastQueryRuntimeData>;

	template <typename VisitorType>
	using TSweepVisitorAdapter = TVisitorAdapter<VisitorType, FSweepVisitor, FSweepQueryRuntimeData>;

	template <typename VisitorType>
	struct TSelfQueryVisitorAdapter
	{
		using FInternalVisitor = FSelfQueryVisitor;

		explicit TSelfQueryVisitorAdapter(VisitorType& Visitor)
			: InternalVisitor(&Callback, &Visitor)
		{
		}

		operator FSelfQueryVisitor& ()
		{
			return InternalVisitor;
		}

	private:
		static void Callback(void* CallbackData, const FUserDataType& UserData0, const FUserDataType& UserData1)
		{
			VisitorType* Visitor = static_cast<VisitorType*>(CallbackData);
			Visitor->Visit(UserData0, UserData1);
		}

		FSelfQueryVisitor InternalVisitor;
	};
} // namespace Chaos::SpatialPartition
