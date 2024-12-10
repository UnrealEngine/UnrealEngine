// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Operations.h"
#include "MuR/CodeVisitor.h"
#include "MuT/CompilerPrivate.h"
#include "MuT/AST.h"

namespace mu
{

    //---------------------------------------------------------------------------------------------
    //! Code optimiser
    //---------------------------------------------------------------------------------------------
    class CodeOptimiser
    {
    public:
        CodeOptimiser( Ptr<CompilerOptions> options, TArray<FStateCompilationData>& states );

        //! Optimise the virtual machine code, using several transforms.
        void OptimiseAST();

    private:

		Ptr<CompilerOptions> Options;

        //!
		TArray<FStateCompilationData>& States;

        //! The max number of optimize iterations is shared across several stages now.
        //! This is how many are left
        int m_optimizeIterationsMax=0;
        int m_optimizeIterationsLeft=0;

        //! Full optimisation pass
        void FullOptimiseAST( ASTOpList& roots, int32 Pass);

        //! Optimise the code of a model for a specific state, generating new instructions and
        //! state information.
        void OptimiseStatesAST();

    };


    //---------------------------------------------------------------------------------------------
    //! Scan a subtree and return true if any op of a type in the provided subset is found.
    //! Intermediate data is used between calls to apply, so don't remove program code or directly
    //! change the instructions. Adding new instructions is ok.
    //---------------------------------------------------------------------------------------------
    class FindOpTypeVisitor
    {
    public:

        FindOpTypeVisitor(const TArray<EOpType>& types)
            : m_typesToFind(types)
        {
        }

        bool Apply( FProgram& program, OP::ADDRESS at );


    private:

        TArray<EOpType> m_typesToFind;

		TArray< TPair<bool,OP::ADDRESS> > Pending;

        // 0 not visited
        // 1 children pending
        // 2 visited and not found
        // 3 visited and found
		TArray<uint8> m_visited;
    };


    //---------------------------------------------------------------------------------------------
    //! Scan a subtree and return true if the expression is constant.
    //! It has the same restrictions that FindOpTypeVisitor
    //---------------------------------------------------------------------------------------------
    class IsConstantVisitor
    {
    public:

        IsConstantVisitor();

        bool Apply( FProgram& program, OP::ADDRESS at );

    private:

        TUniquePtr<FindOpTypeVisitor> m_findOpTypeVisitor;
    };


    //---------------------------------------------------------------------------------------------
    //! ConstantGenerator replaces constant subtrees of operations with an equivalent single
	//! constant value operation. 
    //---------------------------------------------------------------------------------------------
    extern bool ConstantGeneratorAST( const CompilerOptions::Private* options, Ptr<ASTOp>& root, int32 Pass );

    //---------------------------------------------------------------------------------------------
    //! \TODO: shapes, projectors, others? but not switches (they must be unique)
    //---------------------------------------------------------------------------------------------
    extern void DuplicatedDataRemoverAST( ASTOpList& roots );


    //---------------------------------------------------------------------------------------------
    //! Mark all the duplicated code instructions to point at the same operation, leaving the
    //! copies unreachable.
    //---------------------------------------------------------------------------------------------
    extern void DuplicatedCodeRemoverAST( ASTOpList& roots );


    //---------------------------------------------------------------------------------------------
    //! All kinds of optimisations that depend on the meaning of each operation
    //---------------------------------------------------------------------------------------------
    extern bool SemanticOptimiserAST( ASTOpList& roots, const FModelOptimizationOptions& optimisationOptions, int32 Pass);

    //---------------------------------------------------------------------------------------------
    //! Semantic operator that reorders instructions moving expensive ones down to the
    //! leaves of the expressions trying to turn them into constants.
    //---------------------------------------------------------------------------------------------
    extern bool SinkOptimiserAST( ASTOpList& roots, const FModelOptimizationOptions& );

    //---------------------------------------------------------------------------------------------
    //!
    //---------------------------------------------------------------------------------------------
    extern bool SizeOptimiserAST( ASTOpList& roots );

    //---------------------------------------------------------------------------------------------
    //!
    //---------------------------------------------------------------------------------------------
    extern bool LocalLogicOptimiserAST(ASTOpList& roots);

    //---------------------------------------------------------------------------------------------
    //! Discard all LODs beyond the given lod count.
    //---------------------------------------------------------------------------------------------
    class LODCountReducerAST : public Visitor_TopDown_Unique_Cloning
    {
    public:

        LODCountReducerAST( Ptr<ASTOp>& root, uint8 NumExtraLODsToBuildAfterFirstLOD );

    protected:

        Ptr<ASTOp> Visit( Ptr<ASTOp> at, bool& processChildren ) override;

        uint8 NumExtraLODs = 0;
    };


    /** Scan the code in the given subtree and return true if a state runtime parameters is found.
    * Intermediate data is used betwen calls to apply, so don't remove program code or directly
    * change the instructions. Adding new instructions is ok.
	*/
    class RuntimeParameterVisitorAST
    {
    public:

        RuntimeParameterVisitorAST(const FStateCompilationData* pState);

        bool HasAny( const Ptr<ASTOp>& root );

    private:

        const FStateCompilationData* State;

        //!
        struct FPendingItem
        {
            //! 0: indicate subtree pending
            //! 1: indicate children finished
            uint8 ItemType;

            //! 0: everything is relevant
            //! 1: only layouts are relevant
            uint8 OnlyLayoutsRelevant;

            //! Address to visit
            Ptr<ASTOp> At;
        };

        //!
        TArray< FPendingItem > Pending;

        //! Possible op state
        enum class EOpState : uint8
        {
            NotVisited = 0,
            ChildrenPendingFull,
            ChildrenPendingPartial,
            VisitedHasRuntime,
            VisitedFullDoesntHaveRuntime,
            VisitedPartialDoesntHaveRuntime
        };

        TMap<Ptr<ASTOp>, EOpState> Visited;

        //!
        void AddIfNeeded( const FPendingItem& item );

    };


    //---------------------------------------------------------------------------------------------
    //! Remove all texture compression operations that would happen for runtime parameter changes.
    //---------------------------------------------------------------------------------------------
    class RuntimeTextureCompressionRemoverAST : public Visitor_TopDown_Unique_Cloning
    {
    public:

        RuntimeTextureCompressionRemoverAST(FStateCompilationData* state, bool bInAlwaysUncompress );

    protected:

        Ptr<ASTOp> Visit( Ptr<ASTOp> at, bool& processChildren ) override;

    private:

        RuntimeParameterVisitorAST m_hasRuntimeParamVisitor;
		bool bAlwaysUncompress = false;

    };

    //---------------------------------------------------------------------------------------------
    //! Restructure the code to move operations involving runtime parameters as high as possible
    //! in the code tree.
    //---------------------------------------------------------------------------------------------
    class ParameterOptimiserAST : public Visitor_TopDown_Unique_Cloning
    {
    private:

		FStateCompilationData& m_stateProps;
        // unused const GPU_PLATFORM_PROPS& m_gpuPlatformProps;

    public:

        ParameterOptimiserAST(FStateCompilationData&s,
                               const FModelOptimizationOptions& optimisationOptions );

        bool Apply();


    private:

        Ptr<ASTOp> Visit( Ptr<ASTOp> at, bool& processChildren ) override;

        bool m_modified;

        FModelOptimizationOptions OptimisationOptions;

        RuntimeParameterVisitorAST m_hasRuntimeParamVisitor;

    };


    //---------------------------------------------------------------------------------------------
    //! Some masks are optional. If they are null, replace them by a white plain image of the right
    //! size.
    //---------------------------------------------------------------------------------------------
    extern Ptr<ASTOp> EnsureValidMask( Ptr<ASTOp> mask, Ptr<ASTOp> base );


    /** Calculate all the parameters found relevant under a particular operation.This may not
    * incldue all the parameters in the subtree (if because of the operations they are not
    * relevant)
    * It has an internal cache, so don't reuse if the program changes.
	*/
    class SubtreeRelevantParametersVisitorAST
    {
    public:

        void Run( Ptr<ASTOp> Root );

        //! After Run, list of relevant parameters.
        TSet< FString > Parameters;

    private:

        struct FState
        {
            Ptr<ASTOp> Op;
            bool bOnlyLayoutIsRelevant=false;

			FState( Ptr<ASTOp> o=nullptr, bool l=false) : Op(o), bOnlyLayoutIsRelevant(l) {}

            bool operator==(const FState& o) const
            {
                return  Op == o.Op &&
					bOnlyLayoutIsRelevant == o.bOnlyLayoutIsRelevant;
            }

			friend FORCEINLINE uint32 GetTypeHash(const FState& InKey)
			{
				uint32 KeyHash = 0;
				KeyHash = HashCombineFast(KeyHash, ::GetTypeHash(InKey.Op.get()));
				KeyHash = HashCombineFast(KeyHash, ::GetTypeHash(InKey.bOnlyLayoutIsRelevant));
				return KeyHash;
			}
		};


        // Result cache
        // \todo optimise by storing unique lists separately and an index here.
        TMap< FState, TSet<FString> > m_resultCache;
    };

}
