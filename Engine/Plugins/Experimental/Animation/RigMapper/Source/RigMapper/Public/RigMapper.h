// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FRigMapperMultiplyFeature;
struct FRigMapperWsFeature;
struct FRigMapperSdkFeature;
class URigMapperDefinition;

namespace FacialRigMapping
{
	class FEvalNode;
	using EvalPtr = TSharedPtr<FEvalNode>;

	/**
	 * 
	 */
	class RIGMAPPER_API FRigMapper
	{
	public:
		bool LoadDefinition(const URigMapperDefinition* Definition);
		bool SetDirectValue(int32 Index, double Value);
		bool SetDirectValue(const FString& InputName, double Value);
		void Reset();
		bool IsValid() const;

		TMap<FString,double> GetOutputValues(bool bSkipUnset = false) const;
		const TArray<FString>& GetOutputNames() const;
		void GetOutputValuesInOrder(TArray<double>& OutValues) const;
		void GetOptionalOutputValuesInOrder(TArray<TOptional<double>>& OutValues) const;
		void GetOptionalFloatOutputValuesInOrder(TArray<TOptional<float>>& OutValues) const;
		
		void SetDirty() const;

		const TArray<FString>& GetInputNames() const;

	private:
		TMap<FString, EvalPtr> Nodes;
		
		TArray<EvalPtr> OutputNodes;
		TArray<FString> OutputNames;
		
		TArray<EvalPtr> InputNodes;
		TArray<FString> InputNames;
	};

	/**
	 *
	 */
	class FEvalNode
	{
	public:
		explicit FEvalNode(const FString& InName);
		virtual ~FEvalNode(){}
	
		double GetValue() const;
		bool TryGetValue(double &OutValue) const;
		void SetDirect(double Value);
		void Reset();

		virtual void Initialize(const TMap<FString, EvalPtr>& Nodes) {}
		
		bool IsInitialized() const;

	protected:
		bool bInitialized = false;
		
	private:
		virtual bool Evaluate(double &OutValue) const { return false; }

		FString Name;
		mutable TOptional<double> CachedValue;
	};

	/**
	 *
	 */
	class FEvalInputNode : public FEvalNode
	{
	public:
		explicit FEvalInputNode(const FString& InName) : FEvalNode(InName) {}
		
		virtual void Initialize(const TMap<FString, EvalPtr>& Nodes) override { bInitialized = true; }
	};

	/**
	 * 
	 */
	class FEvalNodeWeightedSum : public FEvalNode
	{
	public:
		FEvalNodeWeightedSum(const FRigMapperWsFeature& FeatureDefinition);

	private:
		virtual bool Evaluate(double &OutValue) const override;

		virtual void Initialize(const TMap<FString, EvalPtr>& Nodes) override;

		TMap<FString, double> WeightedLinkedInputNames;
	
		TMap<EvalPtr, double> WeightedLinkedInputs;

		TRange<double> Range;
	};

	/**
	 *
	 */
	class FEvalNodePiecewiseLinear :public FEvalNode
	{
	public:
		FEvalNodePiecewiseLinear(const FRigMapperSdkFeature& FeatureDefinition);

	public:
		static bool Evaluate_Static(const double InputValue, const TArray<TPair<double,double>>& Keys, double &OutValue);
		
	private:
		virtual bool Evaluate(double &OutValue) const override;
		
		virtual void Initialize(const TMap<FString, EvalPtr>& Nodes) override;

	private:
		FString LinkedInputName;
		EvalPtr LinkedInput;
		TArray<TPair<double,double>> Keys;
	};

	/**
	 * 
	 */
	class FEvalNodeMultiply : public FEvalNode
	{
	public:
		explicit FEvalNodeMultiply(const FRigMapperMultiplyFeature& FeatureDefinition);

	private:
		virtual bool Evaluate(double &OutValue) const override;

		virtual void Initialize(const TMap<FString, EvalPtr>& Nodes) override;

		TArray<FString> LinkedInputNames;
		TArray<EvalPtr> LinkedInputs;
	};
}
