// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_NNE_RUNTIME_LITERT

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "NNERuntimeCPU.h"
#include "NNERuntimeNPU.h"
#include "NNETypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace UE::NNE { class FSharedModelData; }
namespace litert { class CompiledModel; class TensorBuffer; }

namespace UE::NNERuntimeLiteRT::Private
{
	struct FLiteRTEnvironment;

	// Per-tensor binding info cached at Init and consumed in RunSync.
	struct FTensorBinding
	{
		// Exact packed tensor size, what RunSync stages from and to the caller's buffer.
		uint64 LogicalSize = 0;

		// LiteRT-managed buffer allocated from the compiled model's requirements; reused across RunSync calls.
		TUniquePtr<litert::TensorBuffer> ManagedBuffer;
	};

	// Shared model-instance core for every LiteRT backend.
	// Instances are stateful and caller-synchronized; concurrent inference takes one instance per thread.
	template <typename InstanceInterface>
	class TModelInstanceLiteRT : public InstanceInterface
	{
	public:
		static TSharedPtr<TModelInstanceLiteRT> Make(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData);

		using ESetInputTensorShapesStatus = typename InstanceInterface::ESetInputTensorShapesStatus;
		using ERunSyncStatus = typename InstanceInterface::ERunSyncStatus;

		virtual ~TModelInstanceLiteRT() override;

		virtual TConstArrayView<UE::NNE::FTensorDesc> GetInputTensorDescs() const override;
		virtual TConstArrayView<UE::NNE::FTensorDesc> GetOutputTensorDescs() const override;
		virtual TConstArrayView<UE::NNE::FTensorShape> GetInputTensorShapes() const override;
		virtual TConstArrayView<UE::NNE::FTensorShape> GetOutputTensorShapes() const override;

		virtual ESetInputTensorShapesStatus SetInputTensorShapes(TConstArrayView<UE::NNE::FTensorShape> InInputShapes) override;

		virtual ERunSyncStatus RunSync(TConstArrayView<UE::NNE::FTensorBindingCPU> InInputBindings, TConstArrayView<UE::NNE::FTensorBindingCPU> InOutputBindings) override;

	private:
		TModelInstanceLiteRT(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData);

		bool Init();

		TSharedRef<FLiteRTEnvironment> Environment;
		TSharedRef<UE::NNE::FSharedModelData> SharedModelData;
		TUniquePtr<litert::CompiledModel> CompiledModel;

		TArray<UE::NNE::FTensorDesc> InputSymbolicDescs;
		TArray<UE::NNE::FTensorDesc> OutputSymbolicDescs;

		TArray<UE::NNE::FTensorShape> InputConcreteShapes;
		TArray<UE::NNE::FTensorShape> OutputConcreteShapes;
		bool bShapesSet = false;

		TArray<FTensorBinding> InputBindings;
		TArray<FTensorBinding> OutputBindings;
	};

	using FModelInstanceCpu = TModelInstanceLiteRT<UE::NNE::IModelInstanceCPU>;
	using FModelInstanceNpu = TModelInstanceLiteRT<UE::NNE::IModelInstanceNPU>;

	class FModelCpu : public UE::NNE::IModelCPU
	{
	public:
		static TSharedPtr<FModelCpu> Make(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData);

		virtual ~FModelCpu() override = default;

		virtual TSharedPtr<UE::NNE::IModelInstanceCPU> CreateModelInstanceCPU() override;

	private:
		FModelCpu(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData);

		TSharedRef<FLiteRTEnvironment> Environment;
		TSharedRef<UE::NNE::FSharedModelData> SharedModelData;
	};

	class FModelNpu : public UE::NNE::IModelNPU
	{
	public:
		static TSharedPtr<FModelNpu> Make(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData);

		virtual ~FModelNpu() override = default;

		virtual TSharedPtr<UE::NNE::IModelInstanceNPU> CreateModelInstanceNPU() override;

	private:
		FModelNpu(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData);

		TSharedRef<FLiteRTEnvironment> Environment;
		TSharedRef<UE::NNE::FSharedModelData> SharedModelData;
	};
} // namespace UE::NNERuntimeLiteRT::Private

#endif // WITH_NNE_RUNTIME_LITERT
