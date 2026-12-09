// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <nrr/ExpressionFitting.h>
#include <nls/Cost.h>
#include <nls/solver/GaussNewtonSolver.h>
#include <nls/functions/PointPointConstraintFunction.h>
#include <nls/functions/ScatterFunction.h>
#include <nls/functions/GatherFunction.h>
#include <nls/functions/AddFunction.h>
#include <nls/functions/ScaleFunction.h>
#include <nls/geometry/AffineVariable.h>
#include <nls/geometry/QuaternionVariable.h>
#include <carbon/utils/TaskThreadPoolUtils.h>


CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

template <class T>
SculptFittingState<T> SculptFittingOptimization<T>::RegisterPose(const Eigen::Matrix<T, 3, -1>& targetVertices,
                                                                 const SculptFittingState<T>& previousState,
                                                                 const std::shared_ptr<RigGeometry<T>>& rigGeometry,
                                                                 const std::shared_ptr<IdentityBlendModel<T>> model,
                                                                 const SculptFittingParams<T>& params,
                                                                 const Eigen::VectorX<T>& mask)
{
    CARBON_ASSERT(previousState.pcaParameters.size() > 0, "Optimization should have initialized previous state as input.");

    SculptFittingState<T> outputData;

    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const int numVertices = (int)rigGeometry->GetMesh(0).NumVertices();

    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsBs = Eigen::VectorXi::Zero(numVertices);

    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;
    }

    for (int i = 0; i < numVertices; ++i)
    {
        gatherIdsBs[i] = 3 * numJoints + i;
    }

    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);

    for (int i = 0; i < numJoints; ++i)
    {
        scatterIdsTrans[i] = 3 * i;
    }
    for (int i = 0; i < numJoints; ++i)
    {
        scatterIdsRot[i] = 3 * i + 1;
    }
    for (int i = 0; i < numJoints; ++i)
    {
        scatterIdsScale[i] = 3 * i + 2;
    }

    AffineVariable<QuaternionVariable<T>> globalTransformVariable;
    globalTransformVariable.SetAffine(previousState.toTargetTransform);
    VectorVariable<T> parametersVar = VectorVariable<T>(previousState.pcaParameters);

    if (!params.fitRigid)
    {
        globalTransformVariable.MakeConstant(/*linear=*/true, /*translation=*/true);
    }

    T degToRad = T(CARBON_PI) / T(180.0);

    std::function<DiffData<T>(Context<T>*)> evaluationFunction = [&](Context<T>* context) {
            Cost<T> cost;

            const DiffData<T> diffParams = parametersVar.Evaluate(context);
            const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable.EvaluateAffine(context);
            const DiffDataMatrix<T, 3, -1> modelValues = model->Evaluate(diffParams);

            DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues,
                                                                                                                     gatherIdsTrans);
            DiffDataMatrix<T, 3, -1> gatheredRotationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues,
                                                                                                                  gatherIdsRot);
            DiffDataMatrix<T, 3, -1> gatheredScaleDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues,
                                                                                                              gatherIdsScale);

            const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredTranslationsDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * 3),
                scatterIdsTrans);
            DiffDataMatrix<T, 3, -1> scatteredRotationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredRotationsDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * 3),
                scatterIdsRot);
            const DiffDataMatrix<T, 3, -1> scatteredScaleDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredScaleDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * 3),
                scatterIdsScale);

            const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(3,
                                                                                                      (int)(rigGeometry->
                                                                                                            GetJointRig().
                                                                                                            NumJoints() * 3),
                                                                                                      degToRad *
                                                                                                      (DiffData<T>(std::move(
                                                                                                                       scatteredRotationsDiff
                                                                                                                       .Value()),
                                                                                                                   scatteredRotationsDiff
                                                                                                                   .JacobianPtr())));

            DiffDataMatrix<T, 3, -1> jointsDiffMatrix = scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;

            DiffData<T> modelConstraints = model->EvaluateRegularization(diffParams);
            const DiffDataMatrix<T, -1, 1> flattenedValues((int)rigGeometry->GetJointRig().NumJoints() * 9, 1,
                                                           std::move(jointsDiffMatrix));

            std::vector<DiffDataMatrix<T, 3, -1>> blendshapeDeltas;
            if (params.fitBlendshapes)
            {
                blendshapeDeltas.emplace_back(GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsBs));
            }
            DiffDataMatrix<T, 3, -1> vertices = std::move(rigGeometry->EvaluateWithPerMeshBlendshapes(diffToTargetTransform,
                                                                                                      flattenedValues,
                                                                                                      blendshapeDeltas,
                                                                                                      { 0 }).MoveVertices().front());

            DiffData<T> residual = PointPointConstraintFunction<T, 3>::Evaluate(vertices,
                                                                                targetVertices,
                                                                                mask,
                                                                                T(1));

            cost.Add(std::move(residual), params.p2pWeight);
            cost.Add(std::move(modelConstraints), params.modelRegularization);

            return cost.CostToDiffData();
        };

    GaussNewtonSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, params.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    outputData.toTargetTransform = globalTransformVariable.Affine();
    outputData.pcaParameters = parametersVar.Value();

    return outputData;
}


template<class T>
SculptFittingState<T> SculptFittingOptimization<T>::RegisterPoseProjectToLinear(
    const std::map<std::string, Eigen::Matrix<T, 3, -1>> &targetVertices,
    const std::map<std::string, std::pair<int, int>> &targetToModelMapping,
    const SculptFittingState<T> &previousState,
    const std::shared_ptr<RigGeometry<T>> &rigGeometry,
    const std::shared_ptr<IdentityBlendModel<T>> model,
    const Eigen::Matrix<T, -1, -1> &linearModel,
    const Eigen::Vector<T, -1> &linearModelMean,
    const SculptFittingParams<T> &params)
{
    CARBON_ASSERT(previousState.pcaParameters.size() > 0, "Optimization should have initialized previous state as input.");

    SculptFittingState<T> outputData;

    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const auto blendshapeMeshIndices = rigGeometry->GetBlendshapeMeshIndices();

    std::vector<std::string> blendshapeNames;
    std::vector<int> blendshapeIndices;
    std::vector<Eigen::VectorXi> gatherIdsBs;
    std::vector<Eigen::VectorX<T>> masks;
    std::vector<Eigen::Matrix<T, 3, -1>> targetVec;

    for (const auto &[name, mapping] : targetToModelMapping)
    {
        LOG_INFO("name {}", name);
        LOG_INFO("mapping {} {}", mapping.first, mapping.second);

        int index = rigGeometry->GetMeshIndex(name);
        auto indexIt = std::find(blendshapeMeshIndices.begin(), blendshapeMeshIndices.end(), index);
        if (indexIt == blendshapeMeshIndices.end())
        {
            LOG_WARNING("Target {} has no blendshapes.");
            continue;
        }

        auto targetIt = targetVertices.find(name);
        if (targetIt == targetVertices.end())
        {
            CARBON_CRITICAL("Register pose failed, bad input arguments.");
        }

        const Eigen::Matrix<T, 3, -1> &targetMeshVertices = targetIt->second;

        const auto &[startRange, rangeSize] = mapping;

        Eigen::VectorXi range = Eigen::VectorXi::Zero(rangeSize);
        Eigen::VectorX<T> mask = Eigen::VectorX<T>::Ones(rangeSize);
        for (int i = 0; i < (int)rangeSize; ++i)
        {
            range[i] = startRange + i;
        }

        blendshapeNames.push_back(name);
        gatherIdsBs.push_back(range);
        blendshapeIndices.push_back(index);
        targetVec.push_back(targetMeshVertices);
        masks.push_back(mask);
    }

    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);

    const int dof = 9;
    const int dofPerTransformType = 3;

    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;

        scatterIdsTrans[i] = dofPerTransformType * i;
        scatterIdsRot[i] = dofPerTransformType * i + 1;
        scatterIdsScale[i] = dofPerTransformType * i + 2;
    }

    // calculate starting gene code modes mixing coefficients
    const auto &A = linearModel;

    const Eigen::Matrix<T, -1, -1> E = Eigen::Matrix<T, -1, -1>::Identity(A.cols(), A.cols());
    const Eigen::Matrix<T, -1, -1> M = (A.transpose() * A + 1e-4 * E).inverse() * A.transpose();

    const Eigen::Vector<T, -1> b = previousState.pcaParameters - linearModelMean;

    const Eigen::Vector<T, -1> x = M * b;
    VectorVariable<T> modesMixingVar = VectorVariable<T>(x);

    AffineVariable<QuaternionVariable<T>> globalTransformVariable;
    globalTransformVariable.SetAffine(previousState.toTargetTransform);

    if (!params.fitRigid)
    {
        globalTransformVariable.MakeConstant(/*linear=*/true, /*translation=*/true);
    }

    T degToRad = T(CARBON_PI) / T(180.0);

    std::function<DiffData<T>(Context<T> *)> evaluationFunction = [&](Context<T> *context)
    {
        Cost<T> cost;

        const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable.EvaluateAffine(context);

        // calculate PCA coefficients by mixing gene code (linear) modes
        const DiffData<T> diffMixParams = modesMixingVar.Evaluate(context);
        const Eigen::Matrix<T, -1, -1> projectedParams = A * diffMixParams.Value() + linearModelMean;

        JacobianConstPtr<T> jacobian;
        if (diffMixParams.HasJacobian())
        {
            jacobian = diffMixParams.Jacobian().Premultiply(A.sparseView());
        }
        const DiffData<T> diffParamsProjected(projectedParams, jacobian);

        const DiffDataMatrix<T, 3, -1> modelValues = model->Evaluate(diffParamsProjected);

        DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsTrans);
        DiffDataMatrix<T, 3, -1> gatheredRotationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsRot);
        DiffDataMatrix<T, 3, -1> gatheredScaleDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsScale);

        const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredTranslationsDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsTrans);

        DiffDataMatrix<T, 3, -1> scatteredRotationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredRotationsDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsRot);

        const DiffDataMatrix<T, 3, -1> scatteredScaleDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredScaleDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsScale);

        const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(
            dofPerTransformType,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            degToRad * (DiffData<T>(std::move(scatteredRotationsDiff.Value()), scatteredRotationsDiff.JacobianPtr())));


        DiffDataMatrix<T, 3, -1> jointsDiffMatrix = scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;

        DiffData<T> modelConstraints = model->EvaluateRegularization(diffParamsProjected);
        const DiffDataMatrix<T, -1, 1> flattenedValues((int)rigGeometry->GetJointRig().NumJoints() * dof, 1, std::move(jointsDiffMatrix));

        std::vector<DiffDataMatrix<T, 3, -1>> blendshapeDeltas;
        if (params.fitBlendshapes)
        {
            for (int i = 0; i < (int)gatherIdsBs.size(); ++i)
            {
                blendshapeDeltas.emplace_back(GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsBs[i]));
            }
        }

        std::vector<DiffDataMatrix<T, 3, -1>> vertices = rigGeometry
                                                             ->EvaluateWithPerMeshBlendshapes(diffToTargetTransform,
                                                                                              flattenedValues,
                                                                                              blendshapeDeltas,
                                                                                              blendshapeIndices)
                                                             .MoveVertices();

        for (int i = 0; i < (int)targetVec.size(); ++i)
        {
            DiffData<T> residual = PointPointConstraintFunction<T, 3>::Evaluate(vertices[i], targetVec[i], masks[i], T(1));

            cost.Add(std::move(residual), params.p2pWeight);
        }

        cost.Add(std::move(modelConstraints), params.modelRegularization);

        return cost.CostToDiffData();
    };

    GaussNewtonSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, params.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    outputData.toTargetTransform = globalTransformVariable.Affine();
    outputData.pcaParameters = A * modesMixingVar.Value() + linearModelMean;

    return outputData;
}


template<class T>
std::vector<SculptFittingState<T>> SculptFittingOptimization<T>::RegisterMultiplePosesProjectToLinear(
    const std::vector<std::map<std::string, Eigen::Matrix<T, 3, -1>>> &targetVertices,
    const std::vector<std::map<std::string, std::pair<int, int>>> &targetToModelMapping,
    const std::vector<SculptFittingState<T>> &previousStates,
    const std::shared_ptr<RigGeometry<T>> &rigGeometry,
    const std::vector<std::shared_ptr<IdentityBlendModel<T>>> models,
    const std::vector<Eigen::Matrix<T, -1, -1>> &linearModels,
    const std::vector<Eigen::Vector<T, -1>> &linearModelsMeans,
    const SculptFittingParams<T> &params)
{
    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const auto blendshapeMeshIndices = rigGeometry->GetBlendshapeMeshIndices();

    std::vector<std::vector<int>> blendshapeIndices(linearModels.size());
    std::vector<std::vector<Eigen::VectorXi>> gatherIdsBs(linearModels.size());
    std::vector<std::vector<Eigen::VectorX<T>>> masks(linearModels.size());
    std::vector<std::vector<Eigen::Matrix<T, 3, -1>>> targetVec(linearModels.size());

    for (int tgt = 0; tgt < (int)linearModels.size(); ++tgt)
    {
        CARBON_ASSERT(previousStates[tgt].pcaParameters.size() > 0, "Optimization should have initialized previous state as input.");
        for (const auto &[name, mapping] : targetToModelMapping[tgt])
        {
            int index = rigGeometry->GetMeshIndex(name);
            auto indexIt = std::find(blendshapeMeshIndices.begin(), blendshapeMeshIndices.end(), index);
            if (indexIt == blendshapeMeshIndices.end())
            {
                LOG_WARNING("Target {} has no blendshapes.");
                continue;
            }

            auto targetIt = targetVertices[tgt].find(name);
            if (targetIt == targetVertices[tgt].end())
            {
                CARBON_CRITICAL("Register pose failed, bad input arguments.");
            }

            const Eigen::Matrix<T, 3, -1> &targetMeshVertices = targetIt->second;

            const auto &[startRange, rangeSize] = mapping;

            Eigen::VectorXi range = Eigen::VectorXi::Zero(rangeSize);
            Eigen::VectorX<T> mask = Eigen::VectorX<T>::Ones(rangeSize);
            for (int i = 0; i < (int)rangeSize; ++i)
            {
                range[i] = startRange + i;
            }

            gatherIdsBs[tgt].push_back(range);
            blendshapeIndices[tgt].push_back(index);
            targetVec[tgt].push_back(targetMeshVertices);
            masks[tgt].push_back(mask);
        }
    }

    

    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);

    const int dof = 9;
    const int dofPerTransformType = 3;

    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;

        scatterIdsTrans[i] = dofPerTransformType * i;
        scatterIdsRot[i] = dofPerTransformType * i + 1;
        scatterIdsScale[i] = dofPerTransformType * i + 2;
    }

    // calculate starting gene code modes mixing coefficients
    const auto &A = linearModels[0];

    const Eigen::Matrix<T, -1, -1> E = Eigen::Matrix<T, -1, -1>::Identity(A.cols(), A.cols());
    const Eigen::Matrix<T, -1, -1> M = (A.transpose() * A + 1e-4 * E).inverse() * A.transpose();

    const Eigen::Vector<T, -1> b = previousStates[0].pcaParameters - linearModelsMeans[0];

    const Eigen::Vector<T, -1> x = M * b;
    VectorVariable<T> modesMixingVar = VectorVariable<T>(x);

    std::vector<AffineVariable<QuaternionVariable<T>>> globalTransformVariable(linearModels.size());
    for (int i = 0; i < (int)globalTransformVariable.size(); ++i)
    {
        globalTransformVariable[i].SetAffine(previousStates[i].toTargetTransform);

        if (!params.fitRigid)
        {
            globalTransformVariable[i].MakeConstant(/*linear=*/true, /*translation=*/true);
        }
    }

    T degToRad = T(CARBON_PI) / T(180.0);

    std::function<DiffData<T>(Context<T> *)> evaluationFunction = [&](Context<T> *context)
    {
        Cost<T> cost;

        const DiffData<T> diffMixParams = modesMixingVar.Evaluate(context);

        for (int tgt = 0; tgt < (int)linearModels.size(); ++tgt)
        {
            const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable[tgt].EvaluateAffine(context);

            // calculate PCA coefficients by mixing gene code (linear) modes
            const auto &A = linearModels[tgt];
            const Eigen::Matrix<T, -1, -1> projectedParams = A * diffMixParams.Value() + linearModelsMeans[tgt];

            JacobianConstPtr<T> jacobian;
            if (diffMixParams.HasJacobian())
            {
                jacobian = diffMixParams.Jacobian().Premultiply(A.sparseView());
            }
            const DiffData<T> diffParamsProjected(projectedParams, jacobian);

            const DiffDataMatrix<T, 3, -1> modelValues = models[tgt]->Evaluate(diffParamsProjected);

            DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsTrans);
            DiffDataMatrix<T, 3, -1> gatheredRotationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsRot);
            DiffDataMatrix<T, 3, -1> gatheredScaleDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsScale);

            const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredTranslationsDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsTrans);

            DiffDataMatrix<T, 3, -1> scatteredRotationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredRotationsDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsRot);

            const DiffDataMatrix<T, 3, -1> scatteredScaleDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredScaleDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsScale);

            const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(
                dofPerTransformType,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                degToRad * (DiffData<T>(std::move(scatteredRotationsDiff.Value()), scatteredRotationsDiff.JacobianPtr())));


            DiffDataMatrix<T, 3, -1> jointsDiffMatrix = scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;

            DiffData<T> modelConstraints = models[tgt]->EvaluateRegularization(diffParamsProjected);
            const DiffDataMatrix<T, -1, 1> flattenedValues((int)rigGeometry->GetJointRig().NumJoints() * dof, 1, std::move(jointsDiffMatrix));

            std::vector<DiffDataMatrix<T, 3, -1>> blendshapeDeltas;
            if (params.fitBlendshapes)
            {
                for (int i = 0; i < (int)gatherIdsBs[tgt].size(); ++i)
                {
                    blendshapeDeltas.emplace_back(GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsBs[tgt][i]));
                }
            }

            std::vector<DiffDataMatrix<T, 3, -1>> vertices = rigGeometry
                                                                 ->EvaluateWithPerMeshBlendshapes(diffToTargetTransform,
                                                                                                  flattenedValues,
                                                                                                  blendshapeDeltas,
                                                                                                  blendshapeIndices[tgt])
                                                                 .MoveVertices();

            for (int i = 0; i < (int)targetVec[tgt].size(); ++i)
            {
                DiffData<T> residual = PointPointConstraintFunction<T, 3>::Evaluate(vertices[i], targetVec[tgt][i], masks[tgt][i], T(1));

                cost.Add(std::move(residual), params.p2pWeight);
            }

            cost.Add(std::move(modelConstraints), params.modelRegularization);
        }

        return cost.CostToDiffData();
    };

    GaussNewtonSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, params.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    std::vector<SculptFittingState<T>> outputData;
    for (int i = 0; i < (int)linearModels.size(); ++i)
    {
        SculptFittingState<T> output;

        output.toTargetTransform = globalTransformVariable[i].Affine();
        output.pcaParameters = linearModels[i] * modesMixingVar.Value() + linearModelsMeans[i];

        outputData.push_back(output);
    }
    

    return outputData;
}


template<class T>
std::vector<SculptFittingState<T>> SculptFittingOptimization<T>::RegisterMultiplePosesPerRegionProjectToLinear(
    const std::vector<std::map<std::string, Eigen::Matrix<T, 3, -1>>> &targetVertices,
    const std::vector<std::map<std::string, std::pair<int, int>>> &targetToModelMapping,
    const std::vector<SculptFittingState<T>> &previousStates,
    const std::shared_ptr<RigGeometry<T>> &rigGeometry,
    const std::vector<std::shared_ptr<IdentityBlendModel<T>>> models,
    const std::vector<std::vector<Eigen::Matrix<T, -1, -1>>> &linearModels,
    const std::vector<std::vector<Eigen::Vector<T, -1>>> &linearModelsMeans,
    const std::vector<std::map<std::string, Eigen::Matrix<T, -1, 1>>> &inputMasks,
    const SculptFittingParams<T> &params)
{
    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const auto blendshapeMeshIndices = rigGeometry->GetBlendshapeMeshIndices();

    int numExpressions = (int)linearModels.size();
    int numRegions = (int)linearModels[0].size();

    std::vector<std::vector<int>> blendshapeIndices(numExpressions);
    std::vector<std::vector<Eigen::VectorXi>> gatherIdsBs(numExpressions);
    std::vector<std::vector<Eigen::VectorX<T>>> masks(numExpressions);
    std::vector<std::vector<Eigen::Matrix<T, 3, -1>>> targetVec(numExpressions);

    for (int tgt = 0; tgt < (int)numExpressions; ++tgt)
    {
        CARBON_ASSERT(previousStates[tgt].pcaParameters.size() > 0, "Optimization should have initialized previous state as input.");
        for (const auto &[name, mapping] : targetToModelMapping[tgt])
        {
            int index = rigGeometry->GetMeshIndex(name);
            auto indexIt = std::find(blendshapeMeshIndices.begin(), blendshapeMeshIndices.end(), index);
            if (indexIt == blendshapeMeshIndices.end())
            {
                LOG_WARNING("Target {} has no blendshapes.", name);

                if (params.fitBlendshapes)
                {
                    continue;
                } 
            }

            auto targetIt = targetVertices[tgt].find(name);
            if (targetIt == targetVertices[tgt].end())
            {
                CARBON_CRITICAL("Register pose failed, bad input arguments.");
            }

            const Eigen::Matrix<T, 3, -1> &targetMeshVertices = targetIt->second;

            const auto &[startRange, rangeSize] = mapping;

            Eigen::VectorXi range = Eigen::VectorXi::Zero(rangeSize);
            for (int i = 0; i < (int)rangeSize; ++i)
            {
                range[i] = startRange + i;
            }

            Eigen::VectorX<T> mask = Eigen::VectorX<T>::Ones(rangeSize);
            auto maskIt = inputMasks[tgt].find(name);
            if (maskIt != inputMasks[tgt].end())
            {
                mask = maskIt->second;
            }

            gatherIdsBs[tgt].push_back(range);
            blendshapeIndices[tgt].push_back(index);
            targetVec[tgt].push_back(targetMeshVertices);
            masks[tgt].push_back(mask);
        }
    }


    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);

    const int dof = 9;
    const int dofPerTransformType = 3;

    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;

        scatterIdsTrans[i] = dofPerTransformType * i;
        scatterIdsRot[i] = dofPerTransformType * i + 1;
        scatterIdsScale[i] = dofPerTransformType * i + 2;
    }

    // calculate starting gene code modes mixing coefficients (zeros)
    std::vector<VectorVariable<T>> modesMixingVars;
    for (int i = 0; i < numRegions; ++i)
    {
        modesMixingVars.push_back(VectorVariable<T>(Eigen::Vector<T, -1>::Zero(linearModels[0][i].cols())));
    }

    // count the number of PCA parameters per target, it is useful later
    std::vector<int> numPCAParams;
    for (int tgt = 0; tgt < (int)numExpressions; ++tgt)
    {
        numPCAParams.push_back(0);
        for (int r = 0; r < numRegions; ++r)
        {
            numPCAParams[numPCAParams.size() - 1] += (int)linearModelsMeans[tgt][r].size();
        }
    }

    std::vector<AffineVariable<QuaternionVariable<T>>> globalTransformVariable(linearModels.size());
    for (int i = 0; i < (int)globalTransformVariable.size(); ++i)
    {
        globalTransformVariable[i].SetAffine(previousStates[i].toTargetTransform);

        if (!params.fitRigid)
        {
            globalTransformVariable[i].MakeConstant(/*linear=*/true, /*translation=*/true);
        }
    }

    T degToRad = T(CARBON_PI) / T(180.0);

    // constraInts and residuals are calculated in a function that is parallelized, thus they are saved for later adding to the cost
    // here we allocate the spaces
    std::vector<std::shared_ptr<DiffData<T>>> modelConstraints(numExpressions);
    std::vector<std::vector<std::shared_ptr<DiffData<T>>>> residuals(numExpressions);

    for (int tgt = 0; tgt < numExpressions; ++tgt)
    {
        residuals[tgt].resize((int)targetVec[tgt].size());
    }

    std::function<DiffData<T>(Context<T> *)> evaluationFunction = [&](Context<T> *context)
    {
        Cost<T> cost;

        std::vector<DiffData<T>> diffMixParams;
        for (int r = 0; r < numRegions; ++r)
        {
            diffMixParams.emplace_back(modesMixingVars[r].Evaluate(context));
        }

        auto perExpressionCostCalc = [&](int startInd, int endInd)
        {
            for (int tgt = startInd; tgt < endInd; ++tgt)
            {
                // calculate number of parameters, variables and the space needed to save the Jacobian
                int numParams = 0;
                int numMixVar = 0;
                int sizeToReserve = 0;
                for (int r = 0; r < numRegions; ++r)
                {
                    numMixVar += (int)diffMixParams[r].Value().size();
                    numParams += (int)linearModelsMeans[tgt][r].size();

                    sizeToReserve += (int)diffMixParams[r].Value().size() * (int)linearModelsMeans[tgt][r].size();
                }

                // This is the Jacobian of "projectedParams" and it "unifies" the Jacobians of diffMixParams
                SparseMatrixPtr<T> jacobianCombined = std::make_shared<SparseMatrix<T>>(numParams, numMixVar);

                if (diffMixParams[0].HasJacobian())
                {
                    jacobianCombined->reserve(sizeToReserve);
                }

                Eigen::Vector<T, -1> projectedParams = Eigen::Vector<T, -1>::Zero(numParams);
                int iter = 0;
                for (int r = 0; r < numRegions; ++r)
                {
                    // calculate PCA coefficients by mixing gene code (linear) modes
                    const auto &A = linearModels[tgt][r];
                    const auto &b = diffMixParams[r].Value();
                    const auto &mean = linearModelsMeans[tgt][r];

                    const Eigen::Vector<T, -1> param = A * b + mean;

                    // save params for later use
                    projectedParams.segment(iter, param.size()) = param;

                    // Every row is started, also for a region without a jacobian (left empty): Eigen's
                    // sequential fill (startVec / insertBackByOuterInner / one finalize at the end) needs
                    // the outer vectors started in order with no gaps.
                    const int start = diffMixParams[r].HasJacobian() ? (int)diffMixParams[r].Jacobian().StartCol() : -1;
                    for (int i = 0; i < (int)A.rows(); ++i)
                    {
                        jacobianCombined->startVec(iter + i);
                        if (start < 0)
                        {
                            continue;
                        }

                        Eigen::Vector<T, -1> row = A.row(i);
                        for (int j = 0; j < (int)A.cols(); ++j)
                        {
                            jacobianCombined->insertBackByOuterInner(iter + i, start + j) = row(j);
                        }
                    }

                    iter += (int)param.size();
                }

                jacobianCombined->finalize();

                JacobianConstPtr<T> jacobian;
                if (diffMixParams[0].HasJacobian())
                {
                    jacobian = std::make_shared<SparseJacobian<T>>(jacobianCombined, (int)diffMixParams[0].Jacobian().StartCol());
                }
                const DiffData<T> diffParamsProjected(projectedParams, jacobian);

                const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable[tgt].EvaluateAffine(context);

                const DiffDataMatrix<T, 3, -1> modelValues = models[tgt]->Evaluate(diffParamsProjected);


                // Start reorganizing the data
                DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsTrans);
                DiffDataMatrix<T, 3, -1> gatheredRotationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsRot);
                DiffDataMatrix<T, 3, -1> gatheredScaleDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsScale);

                const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                    gatheredTranslationsDiff,
                    (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                    scatterIdsTrans);

                DiffDataMatrix<T, 3, -1> scatteredRotationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                    gatheredRotationsDiff,
                    (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                    scatterIdsRot);

                const DiffDataMatrix<T, 3, -1> scatteredScaleDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                    gatheredScaleDiff,
                    (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                    scatterIdsScale);

                const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(
                    dofPerTransformType,
                    (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                    degToRad * (DiffData<T>(std::move(scatteredRotationsDiff.Value()), scatteredRotationsDiff.JacobianPtr())));


                DiffDataMatrix<T, 3, -1> jointsDiffMatrix = scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;

                modelConstraints[tgt] = std::make_shared<DiffData<T>>(models[tgt]->EvaluateRegularization(diffParamsProjected));
                const DiffDataMatrix<T, -1, 1> flattenedValues((int)rigGeometry->GetJointRig().NumJoints() * dof, 1, std::move(jointsDiffMatrix));

                std::vector<DiffDataMatrix<T, 3, -1>> blendshapeDeltas;
                if (params.fitBlendshapes)
                {
                    for (int i = 0; i < (int)gatherIdsBs[tgt].size(); ++i)
                    {
                        blendshapeDeltas.emplace_back(GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsBs[tgt][i]));
                    }
                }

                std::vector<DiffDataMatrix<T, 3, -1>> vertices = rigGeometry
                                                                     ->EvaluateWithPerMeshBlendshapes(diffToTargetTransform,
                                                                                                      flattenedValues,
                                                                                                      blendshapeDeltas,
                                                                                                      blendshapeIndices[tgt])
                                                                     .MoveVertices();

                for (int i = 0; i < (int)targetVec[tgt].size(); ++i)
                {
                    residuals[tgt][i] = std::make_shared<DiffData<T>>(
                        PointPointConstraintFunction<T, 3>::Evaluate(vertices[i], targetVec[tgt][i], masks[tgt][i], T(1)));
                }
            }
        };

        TITAN_NAMESPACE::TaskThreadPoolUtils::RunTaskRangeAndWait(numExpressions, perExpressionCostCalc);

        // add costs in one thread
        for (int tgt = 0; tgt < numExpressions; ++tgt)
        {
            cost.Add(std::move(*modelConstraints[tgt]), params.modelRegularization);

            for (int i = 0; i < (int)targetVec[tgt].size(); ++i)
            {
                cost.Add(std::move(*residuals[tgt][i]), params.p2pWeight);
            }
        }

        return cost.CostToDiffData();
    };

    GaussNewtonSolver<T> solver;
    typename GaussNewtonSolver<T>::Settings settings;
    settings.optimizeForRectangularDenseJacobian = true;
    settings.reg = DiagonalRegularization<T>();
    settings.iterations = params.numIterations;

    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, settings))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    std::vector<SculptFittingState<T>> outputData;
    for (int i = 0; i < (int)numExpressions; ++i)
    {
        SculptFittingState<T> output;
        int iterator = 0;

        output.toTargetTransform = globalTransformVariable[i].Affine();
        output.pcaParameters = Eigen::Vector<T, -1>::Zero(numPCAParams[i]);

        for (int r = 0; r < (int)numRegions; ++r)
        {
            Eigen::Vector<T, -1> pcaCoeff = linearModels[i][r] * modesMixingVars[r].Value() + linearModelsMeans[i][r];
            int length = (int)pcaCoeff.size();

            output.pcaParameters.segment(iterator, length) = pcaCoeff;

            iterator += length;
        }

        outputData.push_back(output);
    }


    return outputData;
}

// =========================================================================================
// RegisterMultiplePosesPerRegionProjectToLinearCorrective (G1a)
// -----------------------------------------------------------------------------------------
// Generalization of RegisterMultiplePosesPerRegionProjectToLinear above. Two differences:
//
//   1. The reconstructed "model values" for each target sum contributions from the target's
//      own corrective model AND its PSD addends. Frozen addends contribute a constant
//      precomputed once outside the GN loop; unfrozen addends are co-optimized via the
//      same shared per-region mixing coefficients b.
//
//   2. Regularization is added once per unique expression in (targets ∪ unfrozen-addends),
//      not per target appearance. Prevents over-regularizing a shared addend whose data
//      term already scales with appearance count.
//
// The shape and order of operations otherwise mirrors the parent function so the math is
// easy to compare side-by-side.
// =========================================================================================
template <class T>
std::vector<CorrectiveFitResult<T>> SculptFittingOptimization<T>::RegisterMultiplePosesPerRegionProjectToLinearCorrective(
    const std::vector<std::map<std::string, Eigen::Matrix<T, 3, -1>>> &targetVertices,
    const std::vector<std::map<std::string, std::pair<int, int>>> &targetToModelMapping,
    const std::vector<SculptFittingState<T>> &previousStates,
    const std::shared_ptr<RigGeometry<T>> &rigGeometry,
    const std::vector<std::shared_ptr<IdentityBlendModel<T>>> &correctiveModels,
    const std::vector<std::vector<Eigen::Matrix<T, -1, -1>>> &correctiveGeneCodeMatrices,
    const std::vector<std::vector<Eigen::Vector<T, -1>>> &correctiveGeneCodeMeans,
    const std::vector<std::string> &targetNames,
    const std::vector<std::vector<CorrectiveFitAddendSpec<T>>> &perTargetAddendSpecs,
    const std::map<std::string, CorrectiveFitAddendData<T>> &addends,
    const std::vector<std::map<std::string, Eigen::Matrix<T, -1, 1>>> &inputMasks,
    const SculptFittingParams<T> &params)
{
    // -----------------------------------------------------------------------------------------
    // Input validation
    // -----------------------------------------------------------------------------------------
    const int numTargets = (int)targetVertices.size();
    CARBON_PRECONDITION(numTargets > 0, "RegisterMultiplePosesPerRegionProjectToLinearCorrective: numTargets must be > 0");
    CARBON_PRECONDITION((int)targetToModelMapping.size() == numTargets,
                        "targetToModelMapping size must match targetVertices");
    CARBON_PRECONDITION((int)previousStates.size() == numTargets,
                        "previousStates size must match targetVertices");
    CARBON_PRECONDITION((int)correctiveModels.size() == numTargets,
                        "correctiveModels size must match targetVertices");
    CARBON_PRECONDITION((int)correctiveGeneCodeMatrices.size() == numTargets,
                        "correctiveGeneCodeMatrices size must match targetVertices");
    CARBON_PRECONDITION((int)correctiveGeneCodeMeans.size() == numTargets,
                        "correctiveGeneCodeMeans size must match targetVertices");
    CARBON_PRECONDITION((int)targetNames.size() == numTargets, "targetNames size must match targetVertices");
    CARBON_PRECONDITION((int)perTargetAddendSpecs.size() == numTargets,
                        "perTargetAddendSpecs size must match targetVertices");
    CARBON_PRECONDITION((int)inputMasks.size() == numTargets, "inputMasks size must match targetVertices");

    const int numRegions = (int)correctiveGeneCodeMatrices[0].size();
    CARBON_PRECONDITION(numRegions > 0, "numRegions must be > 0");

    // Shared mixing-coefficient dimensionality per region — derived from the first target's
    // corrective gene-code matrices. All other expressions (targets and addends) must agree.
    std::vector<int> mixingDimPerRegion(numRegions);
    for (int r = 0; r < numRegions; ++r)
    {
        mixingDimPerRegion[r] = (int)correctiveGeneCodeMatrices[0][r].cols();
    }
    for (int tgt = 0; tgt < numTargets; ++tgt)
    {
        CARBON_PRECONDITION((int)correctiveGeneCodeMatrices[tgt].size() == numRegions,
                            "all targets must declare the same number of regions");
        CARBON_PRECONDITION((int)correctiveGeneCodeMeans[tgt].size() == numRegions,
                            "all targets must declare the same number of regions");
        for (int r = 0; r < numRegions; ++r)
        {
            CARBON_PRECONDITION((int)correctiveGeneCodeMatrices[tgt][r].cols() == mixingDimPerRegion[r],
                                "shared mixing-coefficient dim mismatch in correctiveGeneCodeMatrices");
        }
    }
    for (const auto &[name, addendData] : addends)
    {
        CARBON_PRECONDITION((int)addendData.geneCodeMatrices.size() == numRegions,
                            "all addends must declare the same number of regions as targets");
        CARBON_PRECONDITION((int)addendData.geneCodeMeans.size() == numRegions,
                            "all addends must declare the same number of regions as targets");
        for (int r = 0; r < numRegions; ++r)
        {
            CARBON_PRECONDITION((int)addendData.geneCodeMatrices[r].cols() == mixingDimPerRegion[r],
                                "shared mixing-coefficient dim mismatch in addend gene-code matrices");
        }
    }
    for (int tgt = 0; tgt < numTargets; ++tgt)
    {
        for (const auto &spec : perTargetAddendSpecs[tgt])
        {
            CARBON_PRECONDITION(addends.find(spec.addendName) != addends.end(),
                                "addend referenced by perTargetAddendSpecs is missing from the addends map");
        }
    }

    // -----------------------------------------------------------------------------------------
    // Per-target BS gather setup (identical to RegisterMultiplePosesPerRegionProjectToLinear)
    // -----------------------------------------------------------------------------------------
    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const auto blendshapeMeshIndices = rigGeometry->GetBlendshapeMeshIndices();

    std::vector<std::vector<int>> blendshapeIndices(numTargets);
    std::vector<std::vector<Eigen::VectorXi>> gatherIdsBs(numTargets);
    std::vector<std::vector<Eigen::VectorX<T>>> masks(numTargets);
    std::vector<std::vector<Eigen::Matrix<T, 3, -1>>> targetVec(numTargets);

    for (int tgt = 0; tgt < numTargets; ++tgt)
    {
        CARBON_ASSERT(previousStates[tgt].pcaParameters.size() > 0,
                      "Optimization should have initialized previous state as input.");
        for (const auto &[name, mapping] : targetToModelMapping[tgt])
        {
            int index = rigGeometry->GetMeshIndex(name);
            auto indexIt = std::find(blendshapeMeshIndices.begin(), blendshapeMeshIndices.end(), index);
            if (indexIt == blendshapeMeshIndices.end())
            {
                LOG_WARNING("Target {} has no blendshapes.", name);
                if (params.fitBlendshapes)
                {
                    continue;
                }
            }

            auto targetIt = targetVertices[tgt].find(name);
            if (targetIt == targetVertices[tgt].end())
            {
                CARBON_CRITICAL("Register pose failed, bad input arguments.");
            }
            const Eigen::Matrix<T, 3, -1> &targetMeshVertices = targetIt->second;

            const auto &[startRange, rangeSize] = mapping;
            Eigen::VectorXi range = Eigen::VectorXi::Zero(rangeSize);
            for (int i = 0; i < rangeSize; ++i)
            {
                range[i] = startRange + i;
            }

            Eigen::VectorX<T> mask = Eigen::VectorX<T>::Ones(rangeSize);
            auto maskIt = inputMasks[tgt].find(name);
            if (maskIt != inputMasks[tgt].end())
            {
                mask = maskIt->second;
            }

            gatherIdsBs[tgt].push_back(range);
            blendshapeIndices[tgt].push_back(index);
            targetVec[tgt].push_back(targetMeshVertices);
            masks[tgt].push_back(mask);
        }
    }

    // Joint gather / scatter index tables.
    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);

    const int dof = 9;
    const int dofPerTransformType = 3;
    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;
        scatterIdsTrans[i] = dofPerTransformType * i;
        scatterIdsRot[i] = dofPerTransformType * i + 1;
        scatterIdsScale[i] = dofPerTransformType * i + 2;
    }

    // -----------------------------------------------------------------------------------------
    // Decision variables: shared per-region mixing coefficients + per-target rigid transform
    // -----------------------------------------------------------------------------------------
    std::vector<VectorVariable<T>> modesMixingVars;
    modesMixingVars.reserve(numRegions);
    for (int r = 0; r < numRegions; ++r)
    {
        modesMixingVars.push_back(VectorVariable<T>(Eigen::Vector<T, -1>::Zero(mixingDimPerRegion[r])));
    }

    std::vector<AffineVariable<QuaternionVariable<T>>> globalTransformVariable(numTargets);
    for (int i = 0; i < numTargets; ++i)
    {
        globalTransformVariable[i].SetAffine(previousStates[i].toTargetTransform);
        if (!params.fitRigid)
        {
            globalTransformVariable[i].MakeConstant(/*linear=*/true, /*translation=*/true);
        }
    }

    // -----------------------------------------------------------------------------------------
    // Precompute frozen-addend contributions per target (constant across GN iterations).
    // For each target tgt, frozenContribution[tgt] is the sum over its frozen addends J of
    //   M_J->Evaluate(freezeValue_J) * multiplier_J
    // shaped as (3 x M_J->NumVertices()). Zero matrix when no frozen addends.
    // -----------------------------------------------------------------------------------------
    std::vector<Eigen::Matrix<T, 3, -1>> frozenContribution(numTargets);
    for (int tgt = 0; tgt < numTargets; ++tgt)
    {
        const int modelCols = correctiveModels[tgt]->NumVertices();
        frozenContribution[tgt] = Eigen::Matrix<T, 3, -1>::Zero(3, modelCols);
        for (const auto &spec : perTargetAddendSpecs[tgt])
        {
            const auto &addendData = addends.at(spec.addendName);
            if (!addendData.freezeValue.has_value())
            {
                continue;
            }
            const Eigen::Matrix<T, 3, -1> addendEval = addendData.model->Evaluate(*addendData.freezeValue);
            CARBON_PRECONDITION(addendEval.cols() == modelCols,
                                "frozen addend output dimension does not match the target's corrective model");
            frozenContribution[tgt].noalias() += spec.multiplier * addendEval;
        }
    }

    // -----------------------------------------------------------------------------------------
    // Build the set of unique expressions that contribute regularization. This is the union of:
    //   - All target names (each target's corrective is co-optimized via shared b).
    //   - All unfrozen-addend names referenced by any target.
    // Deduplication uses the name as key.
    //
    // We store a small descriptor per unique expression so the GN-cost lambda can build that
    // expression's projected PCA params from the shared b and then call EvaluateRegularization
    // on the right IdentityBlendModel.
    // -----------------------------------------------------------------------------------------
    struct UniqueExprDesc
    {
        std::shared_ptr<IdentityBlendModel<T>> model;                  // M_X
        const std::vector<Eigen::Matrix<T, -1, -1>> *geneCodeMatrices; // A_X per region (pointer to caller-owned storage)
        const std::vector<Eigen::Vector<T, -1>> *geneCodeMeans;        // mean_X per region
    };
    std::map<std::string, UniqueExprDesc> uniqueExprs;
    for (int tgt = 0; tgt < numTargets; ++tgt)
    {
        const auto &tn = targetNames[tgt];
        if (uniqueExprs.find(tn) == uniqueExprs.end())
        {
            uniqueExprs[tn] = UniqueExprDesc{
                correctiveModels[tgt],
                &correctiveGeneCodeMatrices[tgt],
                &correctiveGeneCodeMeans[tgt]
            };
        }
        for (const auto &spec : perTargetAddendSpecs[tgt])
        {
            const auto &addendData = addends.at(spec.addendName);
            if (addendData.freezeValue.has_value())
            {
                continue; // frozen → constant contribution, no regularization on its (fixed) params
            }
            if (uniqueExprs.find(spec.addendName) == uniqueExprs.end())
            {
                uniqueExprs[spec.addendName] = UniqueExprDesc{
                    addendData.model,
                    &addendData.geneCodeMatrices,
                    &addendData.geneCodeMeans
                };
            }
        }
    }

    // -----------------------------------------------------------------------------------------
    // Helper that, given the per-region DiffData<T> values of the shared b (from a particular
    // GN context), projects them through a single expression's gene-code matrices to produce
    // the expression's PCA params as a DiffData<T> with combined sparse Jacobian wrt b.
    //
    // Mirrors the inline projection loop inside RegisterMultiplePosesPerRegionProjectToLinear
    // (~line 740) — factored out here because we apply it many times per GN iteration (once
    // per (target ∪ unfrozen addend) appearance).
    // -----------------------------------------------------------------------------------------
    auto projectParamsForExpression = [&](
        const std::vector<DiffData<T>> &diffMixParams,
        const std::vector<Eigen::Matrix<T, -1, -1>> &A_perRegion,
        const std::vector<Eigen::Vector<T, -1>> &mean_perRegion) -> DiffData<T>
    {
        int numParams = 0;
        int numMixVar = 0;
        int sizeToReserve = 0;
        for (int r = 0; r < numRegions; ++r)
        {
            numMixVar += (int)diffMixParams[r].Value().size();
            numParams += (int)mean_perRegion[r].size();
            sizeToReserve += (int)diffMixParams[r].Value().size() * (int)mean_perRegion[r].size();
        }

        SparseMatrixPtr<T> jacobianCombined = std::make_shared<SparseMatrix<T>>(numParams, numMixVar);
        if (diffMixParams[0].HasJacobian())
        {
            jacobianCombined->reserve(sizeToReserve);
        }

        Eigen::Vector<T, -1> projectedParams = Eigen::Vector<T, -1>::Zero(numParams);
        int iter = 0;
        for (int r = 0; r < numRegions; ++r)
        {
            const auto &A = A_perRegion[r];
            const auto &b = diffMixParams[r].Value();
            const auto &mean = mean_perRegion[r];
            const Eigen::Vector<T, -1> param = A * b + mean;
            projectedParams.segment(iter, param.size()) = param;

            // Every row started, in order -- see the matching comment in
            // RegisterMultiplePosesPerRegionProjectToLinear above.
            const int start = diffMixParams[r].HasJacobian() ? (int)diffMixParams[r].Jacobian().StartCol() : -1;
            for (int i = 0; i < (int)A.rows(); ++i)
            {
                jacobianCombined->startVec(iter + i);
                if (start < 0)
                {
                    continue;
                }
                Eigen::Vector<T, -1> row = A.row(i);
                for (int j = 0; j < (int)A.cols(); ++j)
                {
                    jacobianCombined->insertBackByOuterInner(iter + i, start + j) = row(j);
                }
            }
            iter += (int)param.size();
        }
        jacobianCombined->finalize();

        JacobianConstPtr<T> jacobian;
        if (diffMixParams[0].HasJacobian())
        {
            jacobian = std::make_shared<SparseJacobian<T>>(jacobianCombined, (int)diffMixParams[0].Jacobian().StartCol());
        }
        return DiffData<T>(std::move(projectedParams), jacobian);
    };

    // -----------------------------------------------------------------------------------------
    // GN cost storage. Residuals are filled in parallel per target; regularization terms are
    // filled sequentially after the parallel section to keep the per-unique-expression dedup
    // simple (and because there are usually far fewer unique exprs than targets * meshes).
    // -----------------------------------------------------------------------------------------
    std::vector<std::vector<std::shared_ptr<DiffData<T>>>> residuals(numTargets);
    for (int tgt = 0; tgt < numTargets; ++tgt)
    {
        residuals[tgt].resize((int)targetVec[tgt].size());
    }
    std::vector<std::shared_ptr<DiffData<T>>> regularizationTerms;

    // -----------------------------------------------------------------------------------------
    // Cost evaluation lambda
    // -----------------------------------------------------------------------------------------
    const T degToRad = T(CARBON_PI) / T(180.0);

    std::function<DiffData<T>(Context<T> *)> evaluationFunction = [&](Context<T> *context)
    {
        Cost<T> cost;

        // Evaluate the shared per-region mixing variables once.
        std::vector<DiffData<T>> diffMixParams;
        diffMixParams.reserve(numRegions);
        for (int r = 0; r < numRegions; ++r)
        {
            diffMixParams.emplace_back(modesMixingVars[r].Evaluate(context));
        }

        // Project each UNIQUE expression's PCA params from the shared b. Computed once per
        // GN iteration; reused both inside per-target residuals (for unfrozen addends and the
        // corrective itself) and for the regularization terms below.
        std::map<std::string, DiffData<T>> diffParamsByExpr;
        for (const auto &[name, desc] : uniqueExprs)
        {
            diffParamsByExpr.emplace(
                name,
                projectParamsForExpression(diffMixParams, *desc.geneCodeMatrices, *desc.geneCodeMeans));
        }

        // ----------- per-target residual calculation (parallel) -----------
        auto perTargetCost = [&](int startIdx, int endIdx)
        {
            for (int tgt = startIdx; tgt < endIdx; ++tgt)
            {
                // Start from the corrective's own contribution: M_T(p_T).
                const DiffData<T> &diffParams_T = diffParamsByExpr.at(targetNames[tgt]);
                DiffDataMatrix<T, 3, -1> modelValues = correctiveModels[tgt]->Evaluate(diffParams_T);

                // Add each unfrozen addend's contribution: mult_J * M_J(p_J).
                // Frozen addends are added once after this loop (precomputed, no Jacobian).
                for (const auto &spec : perTargetAddendSpecs[tgt])
                {
                    const auto &addendData = addends.at(spec.addendName);
                    if (addendData.freezeValue.has_value())
                    {
                        continue;
                    }
                    const DiffData<T> &diffParams_J = diffParamsByExpr.at(spec.addendName);
                    DiffDataMatrix<T, 3, -1> addendEval = addendData.model->Evaluate(diffParams_J);
                    // Scale by multiplier: wrap as DiffData, multiply by scalar, re-wrap.
                    const int rows = (int)addendEval.Rows();
                    const int cols = (int)addendEval.Cols();
                    DiffDataMatrix<T, 3, -1> scaledAddend(
                        rows,
                        cols,
                        spec.multiplier * DiffData<T>(addendEval.Value(), addendEval.JacobianPtr()));
                    modelValues = modelValues + scaledAddend;
                }

                // Add the precomputed frozen contribution as a constant DiffDataMatrix.
                if (frozenContribution[tgt].size() > 0)
                {
                    const int rows = (int)frozenContribution[tgt].rows();
                    const int cols = (int)frozenContribution[tgt].cols();
                    DiffDataMatrix<T, 3, -1> frozenAsDiff(
                        rows,
                        cols,
                        DiffData<T>(
                            Eigen::Map<const Eigen::VectorX<T>>(frozenContribution[tgt].data(), rows * cols),
                            JacobianConstPtr<T>()));
                    modelValues = modelValues + frozenAsDiff;
                }

                // From here on, the gather/scatter -> rig evaluation -> point-point residual
                // is identical to the parent function.
                const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable[tgt].EvaluateAffine(context);

                DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff =
                    GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsTrans);
                DiffDataMatrix<T, 3, -1> gatheredRotationsDiff =
                    GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsRot);
                DiffDataMatrix<T, 3, -1> gatheredScaleDiff =
                    GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsScale);

                const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff =
                    ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                        gatheredTranslationsDiff,
                        (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                        scatterIdsTrans);
                DiffDataMatrix<T, 3, -1> scatteredRotationsDiff =
                    ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                        gatheredRotationsDiff,
                        (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                        scatterIdsRot);
                const DiffDataMatrix<T, 3, -1> scatteredScaleDiff =
                    ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                        gatheredScaleDiff,
                        (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                        scatterIdsScale);
                const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(
                    dofPerTransformType,
                    (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                    degToRad * (DiffData<T>(std::move(scatteredRotationsDiff.Value()), scatteredRotationsDiff.JacobianPtr())));

                DiffDataMatrix<T, 3, -1> jointsDiffMatrix =
                    scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;
                const DiffDataMatrix<T, -1, 1> flattenedValues(
                    (int)rigGeometry->GetJointRig().NumJoints() * dof, 1, std::move(jointsDiffMatrix));

                std::vector<DiffDataMatrix<T, 3, -1>> blendshapeDeltas;
                if (params.fitBlendshapes)
                {
                    for (int i = 0; i < (int)gatherIdsBs[tgt].size(); ++i)
                    {
                        blendshapeDeltas.emplace_back(
                            GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsBs[tgt][i]));
                    }
                }

                std::vector<DiffDataMatrix<T, 3, -1>> vertices = rigGeometry
                    ->EvaluateWithPerMeshBlendshapes(diffToTargetTransform,
                                                     flattenedValues,
                                                     blendshapeDeltas,
                                                     blendshapeIndices[tgt])
                    .MoveVertices();

                for (int i = 0; i < (int)targetVec[tgt].size(); ++i)
                {
                    residuals[tgt][i] = std::make_shared<DiffData<T>>(
                        PointPointConstraintFunction<T, 3>::Evaluate(vertices[i], targetVec[tgt][i], masks[tgt][i], T(1)));
                }
            }
        };

        TITAN_NAMESPACE::TaskThreadPoolUtils::RunTaskRangeAndWait(numTargets, perTargetCost);

        // ----------- regularization (once per unique expression) -----------
        regularizationTerms.clear();
        regularizationTerms.reserve(uniqueExprs.size());
        for (const auto &[name, desc] : uniqueExprs)
        {
            regularizationTerms.emplace_back(
                std::make_shared<DiffData<T>>(desc.model->EvaluateRegularization(diffParamsByExpr.at(name))));
        }

        // ----------- sum costs -----------
        for (auto &reg : regularizationTerms)
        {
            cost.Add(std::move(*reg), params.modelRegularization);
        }
        for (int tgt = 0; tgt < numTargets; ++tgt)
        {
            for (int i = 0; i < (int)targetVec[tgt].size(); ++i)
            {
                cost.Add(std::move(*residuals[tgt][i]), params.p2pWeight);
            }
        }

        return cost.CostToDiffData();
    };

    // -----------------------------------------------------------------------------------------
    // Gauss-Newton solve. Settings mirror the parent function.
    // -----------------------------------------------------------------------------------------
    GaussNewtonSolver<T> solver;
    typename GaussNewtonSolver<T>::Settings settings;
    settings.optimizeForRectangularDenseJacobian = true;
    settings.reg = DiagonalRegularization<T>();
    settings.iterations = params.numIterations;

    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, settings))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    // -----------------------------------------------------------------------------------------
    // Pack outputs: per target, the corrective's recovered PCA params (concatenated over
    // regions) plus the derived params for any unfrozen addend the target touched.
    // -----------------------------------------------------------------------------------------
    std::vector<CorrectiveFitResult<T>> outputs(numTargets);
    for (int tgt = 0; tgt < numTargets; ++tgt)
    {
        int numPcaParams = 0;
        for (int r = 0; r < numRegions; ++r)
        {
            numPcaParams += (int)correctiveGeneCodeMeans[tgt][r].size();
        }
        outputs[tgt].correctiveState.toTargetTransform = globalTransformVariable[tgt].Affine();
        outputs[tgt].correctiveState.pcaParameters = Eigen::Vector<T, -1>::Zero(numPcaParams);

        int iterator = 0;
        for (int r = 0; r < numRegions; ++r)
        {
            const Eigen::Vector<T, -1> pcaCoeff =
                correctiveGeneCodeMatrices[tgt][r] * modesMixingVars[r].Value()
                + correctiveGeneCodeMeans[tgt][r];
            const int length = (int)pcaCoeff.size();
            outputs[tgt].correctiveState.pcaParameters.segment(iterator, length) = pcaCoeff;
            iterator += length;
        }

        // For each unfrozen addend referenced by this target, project the final b through
        // A_J / mean_J to recover the addend's derived PCA params. Frozen addends are skipped
        // (their params equal the supplied freezeValue, which the caller already knows).
        for (const auto &spec : perTargetAddendSpecs[tgt])
        {
            const auto &addendData = addends.at(spec.addendName);
            if (addendData.freezeValue.has_value())
            {
                continue;
            }
            // Build the derived params from the final b for this addend.
            int addendNumParams = 0;
            for (int r = 0; r < numRegions; ++r)
            {
                addendNumParams += (int)addendData.geneCodeMeans[r].size();
            }
            Eigen::Vector<T, -1> p_J = Eigen::Vector<T, -1>::Zero(addendNumParams);
            int it = 0;
            for (int r = 0; r < numRegions; ++r)
            {
                const Eigen::Vector<T, -1> seg =
                    addendData.geneCodeMatrices[r] * modesMixingVars[r].Value() + addendData.geneCodeMeans[r];
                p_J.segment(it, seg.size()) = seg;
                it += (int)seg.size();
            }
            outputs[tgt].updatedAddends[spec.addendName] = std::move(p_J);
        }
    }

    return outputs;
}

template <class T>
SculptFittingState<T> SculptFittingOptimization<T>::RegisterPose(const std::map<std::string, Eigen::Matrix<T, 3, -1>>& targetVertices,
                                                                 const std::map<std::string, Eigen::VectorX<T>>& masks,
                                                                 const std::map<std::string, std::pair<int, int>>& targetToModelMapping,
                                                                 const SculptFittingState<T>& previousState,
                                                                 const std::shared_ptr<RigGeometry<T>>& rigGeometry,
                                                                 const std::shared_ptr<IdentityBlendModel<T>> model,
                                                                 const SculptFittingParams<T>& params)
{
    CARBON_ASSERT(previousState.pcaParameters.size() > 0, "Optimization should have initialized previous state as input.");

    SculptFittingState<T> outputData;

    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const auto blendshapeMeshIndices = rigGeometry->GetBlendshapeMeshIndices();

    std::vector<std::string> blendshapeNames;
    std::vector<int> blendshapeIndices;
    std::vector<Eigen::VectorXi> gatherIdsBs;
    std::vector<Eigen::VectorX<T>> localMasks;
    std::vector<Eigen::Matrix<T, 3, -1>> targetVec;

    for (const auto& [name, mapping] : targetToModelMapping)
    {
        int index = rigGeometry->GetMeshIndex(name);
        auto indexIt = std::find(blendshapeMeshIndices.begin(), blendshapeMeshIndices.end(), index);
        if (indexIt == blendshapeMeshIndices.end())
        {
            LOG_WARNING("Target {} has no blendshapes.");
            continue;
        }

        auto targetIt = targetVertices.find(name);
        if (targetIt == targetVertices.end())
        {
            CARBON_CRITICAL("Register pose failed, bad input arguments.");
        }

        auto maskIt = masks.find(name);

        const Eigen::Matrix<T, 3, -1>& targetMeshVertices = targetIt->second;

        const auto& [startRange, rangeSize] = mapping;

        Eigen::VectorXi range = Eigen::VectorXi::Zero(rangeSize);
        Eigen::VectorX<T> mask = Eigen::VectorX<T>::Ones(rangeSize);
        if (maskIt != masks.end())
        {
            mask = maskIt->second;
        }

        for (int i = 0; i < (int)rangeSize; ++i)
        {
            range[i] = startRange + i;
        }

        blendshapeNames.push_back(name);
        gatherIdsBs.push_back(range);
        blendshapeIndices.push_back(index);
        targetVec.push_back(targetMeshVertices);
        localMasks.push_back(mask);

    }

    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);

    const int dof = 9;
    const int dofPerTransformType = 3;

    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;

        scatterIdsTrans[i] = dofPerTransformType * i;
        scatterIdsRot[i] = dofPerTransformType * i + 1;
        scatterIdsScale[i] = dofPerTransformType * i + 2;
    }

    AffineVariable<QuaternionVariable<T>> globalTransformVariable;
    globalTransformVariable.SetAffine(previousState.toTargetTransform);
    VectorVariable<T> parametersVar = VectorVariable<T>(previousState.pcaParameters);

    if (!params.fitRigid)
    {
        globalTransformVariable.MakeConstant(/*linear=*/true, /*translation=*/true);
    }

    T degToRad = T(CARBON_PI) / T(180.0);

    std::function<DiffData<T>(Context<T>*)> evaluationFunction = [&](Context<T>* context) 
    {
            Cost<T> cost;

            const DiffData<T> diffParams = parametersVar.Evaluate(context);
            const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable.EvaluateAffine(context);
            const DiffDataMatrix<T, 3, -1> modelValues = model->Evaluate(diffParams);

            DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsTrans);
            DiffDataMatrix<T, 3, -1> gatheredRotationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsRot);
            DiffDataMatrix<T, 3, -1> gatheredScaleDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsScale);

            const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredTranslationsDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsTrans);

            DiffDataMatrix<T, 3, -1> scatteredRotationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredRotationsDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsRot);

            const DiffDataMatrix<T, 3, -1> scatteredScaleDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredScaleDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsScale);

            const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(dofPerTransformType,
                                                                                                      (int)(rigGeometry->
                                                                                                            GetJointRig().
                                                                                                            NumJoints() * dofPerTransformType),
                                                                                                      degToRad *
                                                                                                      (DiffData<T>(std::move(
                                                                                                                       scatteredRotationsDiff
                                                                                                                       .Value()),
                                                                                                                   scatteredRotationsDiff
                                                                                                                   .JacobianPtr())));


            DiffDataMatrix<T, 3, -1> jointsDiffMatrix = scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;

            DiffData<T> modelConstraints = model->EvaluateRegularization(diffParams);
            const DiffDataMatrix<T, -1, 1> flattenedValues((int)rigGeometry->GetJointRig().NumJoints() * dof, 1,
                                                           std::move(jointsDiffMatrix));

            std::vector<DiffDataMatrix<T, 3, -1>> blendshapeDeltas;
            if (params.fitBlendshapes)
            {
                for (int i = 0; i < (int)gatherIdsBs.size(); ++i)
                {
                    blendshapeDeltas.emplace_back(GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsBs[i]));
                }
            }

            std::vector<DiffDataMatrix<T, 3, -1>> vertices = rigGeometry->EvaluateWithPerMeshBlendshapes(diffToTargetTransform,
                                                                                                         flattenedValues,
                                                                                                         blendshapeDeltas,
                                                                                                         blendshapeIndices).MoveVertices();

            for (int i = 0; i < (int)targetVec.size(); ++i)
            {
                DiffData<T> residual = PointPointConstraintFunction<T, 3>::Evaluate(vertices[i],
                                                                                    targetVec[i],
                                                                                    localMasks[i],
                                                                                    T(1));

                cost.Add(std::move(residual), params.p2pWeight);
            }

            cost.Add(std::move(modelConstraints), params.modelRegularization);

            return cost.CostToDiffData();
        };

    GaussNewtonSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, params.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    outputData.toTargetTransform = globalTransformVariable.Affine();
    outputData.pcaParameters = parametersVar.Value();

    return outputData;
}

template<class T>
std::vector<SculptFittingState<T>> SculptFittingOptimization<T>::RegisterMultiplePosesJointsOnlyProjectToLinear(
    const std::vector<std::map<std::string, Eigen::Matrix<T, 3, -1>>> &targetVertices,
    const std::vector<std::map<std::string, std::pair<int, int>>> &targetToModelMapping,
    const std::vector<SculptFittingState<T>> &previousStates,
    const std::shared_ptr<RigGeometry<T>> &rigGeometry,
    const std::shared_ptr<IdentityBlendModel<T>> jointsModel,
    const std::vector<Eigen::Matrix<T, -1, -1>> &linearModels,
    const std::vector<Eigen::Vector<T, -1>> &linearModelsMeans,
    const SculptFittingParams<T> &params)
{
    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const auto blendshapeMeshIndices = rigGeometry->GetBlendshapeMeshIndices();

    std::vector<std::vector<Eigen::VectorX<T>>> masks(linearModels.size());
    std::vector<std::vector<Eigen::Matrix<T, 3, -1>>> targetVec(linearModels.size());
    std::vector<std::vector<int>> targetIndices(linearModels.size());

    for (int tgt = 0; tgt < (int)linearModels.size(); ++tgt)
    {
        CARBON_ASSERT(previousStates[tgt].pcaParameters.size() > 0, "Optimization should have initialized previous state as input.");

        for (const auto &[name, mapping] : targetToModelMapping[tgt])
        {
            int index = rigGeometry->GetMeshIndex(name);

            auto targetIt = targetVertices[tgt].find(name);
            if (targetIt == targetVertices[tgt].end())
            {
                CARBON_CRITICAL("Register pose failed, bad input arguments.");
            }

            const Eigen::Matrix<T, 3, -1> &targetMeshVertices = targetIt->second;

            const auto &[startRange, rangeSize] = mapping;

            Eigen::VectorXi range = Eigen::VectorXi::Zero(rangeSize);
            Eigen::VectorX<T> mask = Eigen::VectorX<T>::Ones(rangeSize);
            for (int i = 0; i < (int)rangeSize; ++i)
            {
                range[i] = startRange + i;
            }

            targetVec[tgt].push_back(targetMeshVertices);
            masks[tgt].push_back(mask);
            targetIndices[tgt].push_back(index);
        }
    }

    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);

    const int dof = 9;
    const int dofPerTransformType = 3;

    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;

        scatterIdsTrans[i] = dofPerTransformType * i;
        scatterIdsRot[i] = dofPerTransformType * i + 1;
        scatterIdsScale[i] = dofPerTransformType * i + 2;
    }

    std::vector<AffineVariable<QuaternionVariable<T>>> globalTransformVariable(linearModels.size());

    for (int i = 0; i < (int)globalTransformVariable.size(); ++i)
    {
        globalTransformVariable[i].SetAffine(previousStates[i].toTargetTransform);

        if (!params.fitRigid)
        {
            globalTransformVariable[i].MakeConstant(/*linear=*/true, /*translation=*/true);
        }
    }
    

    T degToRad = T(CARBON_PI) / T(180.0);

    // calculate starting gene code modes mixing coefficients
    const auto &A = linearModels[0];

    const Eigen::Matrix<T, -1, -1> E = Eigen::Matrix<T, -1, -1>::Identity(A.cols(), A.cols());
    const Eigen::Matrix<T, -1, -1> M = (A.transpose() * A + 1e-4 * E).inverse() * A.transpose();

    const Eigen::Vector<T, -1> b = previousStates[0].pcaParameters - linearModelsMeans[0];

    const Eigen::Vector<T, -1> x = M * b;
    VectorVariable<T> modesMixingVar = VectorVariable<T>(x);

    std::function<DiffData<T>(Context<T> *)> evaluationFunction = [&](Context<T> *context)
    {
        Cost<T> cost;
        const DiffData<T> diffMixParams = modesMixingVar.Evaluate(context);

        for (int tgt = 0; tgt < (int)linearModels.size(); ++tgt)
        {
            const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable[tgt].EvaluateAffine(context);

            const Eigen::Matrix<T, -1, -1> projectedParams = linearModels[tgt] * diffMixParams.Value() + linearModelsMeans[tgt];

            JacobianConstPtr<T> jacobian;
            if (diffMixParams.HasJacobian())
            {
                jacobian = diffMixParams.Jacobian().Premultiply(linearModels[tgt].sparseView());
            }

            const DiffData<T> diffParamsProjected(projectedParams, jacobian);

            const DiffDataMatrix<T, 3, -1> modelValues = jointsModel->Evaluate(diffParamsProjected);

            DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsTrans);
            DiffDataMatrix<T, 3, -1> gatheredRotationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsRot);
            DiffDataMatrix<T, 3, -1> gatheredScaleDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsScale);

            const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredTranslationsDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsTrans);

            DiffDataMatrix<T, 3, -1> scatteredRotationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredRotationsDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsRot);

            const DiffDataMatrix<T, 3, -1> scatteredScaleDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
                gatheredScaleDiff,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                scatterIdsScale);

            const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(
                dofPerTransformType,
                (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
                degToRad * (DiffData<T>(std::move(scatteredRotationsDiff.Value()), scatteredRotationsDiff.JacobianPtr())));

            DiffDataMatrix<T, 3, -1> jointsDiffMatrix = scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;

            DiffData<T> modelConstraints = jointsModel->EvaluateRegularization(diffParamsProjected);
            const DiffDataMatrix<T, -1, 1> flattenedValues((int)rigGeometry->GetJointRig().NumJoints() * dof, 1, std::move(jointsDiffMatrix));


            std::vector<DiffDataMatrix<T, 3, -1>>
                vertices = rigGeometry->EvaluateWithPerMeshBlendshapes(diffToTargetTransform, flattenedValues, {}, targetIndices[tgt]).MoveVertices();

            for (int i = 0; i < (int)targetVec[tgt].size(); ++i)
            {
                DiffData<T> residual = PointPointConstraintFunction<T, 3>::Evaluate(vertices[i], targetVec[tgt][i], masks[tgt][i], T(1));

                cost.Add(std::move(residual), params.p2pWeight);
            }

            cost.Add(std::move(modelConstraints), params.modelRegularization);
        }

        return cost.CostToDiffData();
    };

    GaussNewtonSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, params.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    std::vector<SculptFittingState<T>> outputData;
    for (int i = 0; i < (int)linearModels.size(); ++i)
    {
        SculptFittingState<T> output;

        output.toTargetTransform = globalTransformVariable[i].Affine();
        output.pcaParameters = linearModels[i] * modesMixingVar.Value() + linearModelsMeans[i];

        outputData.push_back(output);
    }


    return outputData;
}

template<class T>
SculptFittingState<T> SculptFittingOptimization<T>::RegisterPoseJointsOnlyProjectToLinear(
    const std::map<std::string, Eigen::Matrix<T, 3, -1>> &targetVertices,
    const std::map<std::string, std::pair<int, int>> &targetToModelMapping,
    const SculptFittingState<T> &previousState,
    const std::shared_ptr<RigGeometry<T>> &rigGeometry,
    const std::shared_ptr<IdentityBlendModel<T>> model,
    const Eigen::Matrix<T, -1, -1> &linearModel,
    const Eigen::Vector<T, -1> &linearModelMean,
    const SculptFittingParams<T> &params)
{
    CARBON_ASSERT(previousState.pcaParameters.size() > 0, "Optimization should have initialized previous state as input.");

    SculptFittingState<T> outputData;

    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const auto blendshapeMeshIndices = rigGeometry->GetBlendshapeMeshIndices();

    std::vector<Eigen::VectorX<T>> masks;
    std::vector<Eigen::Matrix<T, 3, -1>> targetVec;
    std::vector<int> targetIndices;

    for (const auto &[name, mapping] : targetToModelMapping)
    {
        int index = rigGeometry->GetMeshIndex(name);

        auto targetIt = targetVertices.find(name);
        if (targetIt == targetVertices.end())
        {
            CARBON_CRITICAL("Register pose failed, bad input arguments.");
        }

        const Eigen::Matrix<T, 3, -1> &targetMeshVertices = targetIt->second;

        const auto &[startRange, rangeSize] = mapping;

        Eigen::VectorXi range = Eigen::VectorXi::Zero(rangeSize);
        Eigen::VectorX<T> mask = Eigen::VectorX<T>::Ones(rangeSize);
        for (int i = 0; i < (int)rangeSize; ++i)
        {
            range[i] = startRange + i;
        }

        targetVec.push_back(targetMeshVertices);
        masks.push_back(mask);
        targetIndices.push_back(index);
    }

    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);

    const int dof = 9;
    const int dofPerTransformType = 3;

    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;

        scatterIdsTrans[i] = dofPerTransformType * i;
        scatterIdsRot[i] = dofPerTransformType * i + 1;
        scatterIdsScale[i] = dofPerTransformType * i + 2;
    }

    AffineVariable<QuaternionVariable<T>> globalTransformVariable;
    globalTransformVariable.SetAffine(previousState.toTargetTransform);

    if (!params.fitRigid)
    {
        globalTransformVariable.MakeConstant(/*linear=*/true, /*translation=*/true);
    }

    T degToRad = T(CARBON_PI) / T(180.0);

    // calculate starting gene code modes mixing coefficients
    const auto &A = linearModel;

    const Eigen::Matrix<T, -1, -1> E = Eigen::Matrix<T, -1, -1>::Identity(A.cols(), A.cols());
    const Eigen::Matrix<T, -1, -1> M = (A.transpose() * A + 1e-4 * E).inverse() * A.transpose();

    const Eigen::Vector<T, -1> b = previousState.pcaParameters - linearModelMean;

    const Eigen::Vector<T, -1> x = M * b;
    VectorVariable<T> modesMixingVar = VectorVariable<T>(x);

    std::function<DiffData<T>(Context<T> *)> evaluationFunction = [&](Context<T> *context)
    {
        Cost<T> cost;

        const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable.EvaluateAffine(context);

        const DiffData<T> diffMixParams = modesMixingVar.Evaluate(context);

        const Eigen::Matrix<T, -1, -1> projectedParams = A * diffMixParams.Value() + linearModelMean;

        JacobianConstPtr<T> jacobian;
        if (diffMixParams.HasJacobian())
        {
            jacobian = diffMixParams.Jacobian().Premultiply(A.sparseView());
        }

        const DiffData<T> diffParamsProjected(projectedParams, jacobian);
        
        const DiffDataMatrix<T, 3, -1> modelValues = model->Evaluate(diffParamsProjected);

        DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsTrans);
        DiffDataMatrix<T, 3, -1> gatheredRotationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsRot);
        DiffDataMatrix<T, 3, -1> gatheredScaleDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsScale);

        const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredTranslationsDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsTrans);

        DiffDataMatrix<T, 3, -1> scatteredRotationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredRotationsDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsRot);

        const DiffDataMatrix<T, 3, -1> scatteredScaleDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredScaleDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsScale);

        const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(
            dofPerTransformType,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            degToRad * (DiffData<T>(std::move(scatteredRotationsDiff.Value()), scatteredRotationsDiff.JacobianPtr())));

        DiffDataMatrix<T, 3, -1> jointsDiffMatrix = scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;

        DiffData<T> modelConstraints = model->EvaluateRegularization(diffParamsProjected);
        const DiffDataMatrix<T, -1, 1> flattenedValues((int)rigGeometry->GetJointRig().NumJoints() * dof, 1, std::move(jointsDiffMatrix));


        std::vector<DiffDataMatrix<T, 3, -1>>
            vertices = rigGeometry->EvaluateWithPerMeshBlendshapes(diffToTargetTransform, flattenedValues, {}, targetIndices).MoveVertices();

        for (int i = 0; i < (int)targetVec.size(); ++i)
        {
            DiffData<T> residual = PointPointConstraintFunction<T, 3>::Evaluate(vertices[i], targetVec[i], masks[i], T(1));

            cost.Add(std::move(residual), params.p2pWeight);
        }

        cost.Add(std::move(modelConstraints), params.modelRegularization);

        return cost.CostToDiffData();
    };

    GaussNewtonSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, params.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    outputData.toTargetTransform = globalTransformVariable.Affine();
    outputData.pcaParameters = A * modesMixingVar.Value() + linearModelMean;

    return outputData;
}

template<class T>
SculptFittingState<T> SculptFittingOptimization<T>::RegisterPoseJointsOnly(const std::map<std::string, Eigen::Matrix<T, 3, -1>> &targetVertices,
                                                                           const std::map<std::string, std::pair<int, int>> &targetToModelMapping,
                                                                           const SculptFittingState<T> &previousState,
                                                                           const std::shared_ptr<RigGeometry<T>> &rigGeometry,
                                                                           const std::shared_ptr<IdentityBlendModel<T>> model,
                                                                           const SculptFittingParams<T> &params)
{
    CARBON_ASSERT(previousState.pcaParameters.size() > 0, "Optimization should have initialized previous state as input.");

    SculptFittingState<T> outputData;

    const int numJoints = (int)rigGeometry->GetJointRig().NumJoints();
    const auto blendshapeMeshIndices = rigGeometry->GetBlendshapeMeshIndices();

    std::vector<Eigen::VectorX<T>> masks;
    std::vector<Eigen::Matrix<T, 3, -1>> targetVec;
    std::vector<int> targetIndices;

    for (const auto &[name, mapping] : targetToModelMapping)
    {
        int index = rigGeometry->GetMeshIndex(name);

        auto targetIt = targetVertices.find(name);
        if (targetIt == targetVertices.end())
        {
            CARBON_CRITICAL("Register pose failed, bad input arguments.");
        }

        const Eigen::Matrix<T, 3, -1> &targetMeshVertices = targetIt->second;

        const auto &[startRange, rangeSize] = mapping;

        Eigen::VectorXi range = Eigen::VectorXi::Zero(rangeSize);
        Eigen::VectorX<T> mask = Eigen::VectorX<T>::Ones(rangeSize);
        for (int i = 0; i < (int)rangeSize; ++i)
        {
            range[i] = startRange + i;
        }

        targetVec.push_back(targetMeshVertices);
        masks.push_back(mask);
        targetIndices.push_back(index);
    }

    Eigen::VectorXi scatterIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi scatterIdsScale = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsTrans = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsRot = Eigen::VectorXi::Zero(numJoints);
    Eigen::VectorXi gatherIdsScale = Eigen::VectorXi::Zero(numJoints);

    const int dof = 9;
    const int dofPerTransformType = 3;

    for (int i = 0; i < numJoints; ++i)
    {
        gatherIdsTrans[i] = i;
        gatherIdsRot[i] = numJoints + i;
        gatherIdsScale[i] = 2 * numJoints + i;

        scatterIdsTrans[i] = dofPerTransformType * i;
        scatterIdsRot[i] = dofPerTransformType * i + 1;
        scatterIdsScale[i] = dofPerTransformType * i + 2;
    }

    AffineVariable<QuaternionVariable<T>> globalTransformVariable;
    globalTransformVariable.SetAffine(previousState.toTargetTransform);
    VectorVariable<T> parametersVar = VectorVariable<T>(previousState.pcaParameters);

    if (!params.fitRigid)
    {
        globalTransformVariable.MakeConstant(/*linear=*/true, /*translation=*/true);
    }

    T degToRad = T(CARBON_PI) / T(180.0);

    std::function<DiffData<T>(Context<T> *)> evaluationFunction = [&](Context<T> *context)
    {
        Cost<T> cost;

        const DiffData<T> diffParams = parametersVar.Evaluate(context);
        const DiffDataAffine<T, 3, 3> diffToTargetTransform = globalTransformVariable.EvaluateAffine(context);
        const DiffDataMatrix<T, 3, -1> modelValues = model->Evaluate(diffParams);

        DiffDataMatrix<T, 3, -1> gatheredTranslationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsTrans);
        DiffDataMatrix<T, 3, -1> gatheredRotationsDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsRot);
        DiffDataMatrix<T, 3, -1> gatheredScaleDiff = GatherFunction<T>::template GatherColumns<3, -1, -1>(modelValues, gatherIdsScale);

        const DiffDataMatrix<T, 3, -1> scatteredTranslationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredTranslationsDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsTrans);

        DiffDataMatrix<T, 3, -1> scatteredRotationsDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredRotationsDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsRot);

        const DiffDataMatrix<T, 3, -1> scatteredScaleDiff = ScatterFunction<T>::template ScatterColumns<3, -1, -1>(
            gatheredScaleDiff,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            scatterIdsScale);

        const DiffDataMatrix<T, 3, -1> scatteredRotationsDiffAsRadians = DiffDataMatrix<T, 3, -1>(
            dofPerTransformType,
            (int)(rigGeometry->GetJointRig().NumJoints() * dofPerTransformType),
            degToRad * (DiffData<T>(std::move(scatteredRotationsDiff.Value()), scatteredRotationsDiff.JacobianPtr())));

        DiffDataMatrix<T, 3, -1> jointsDiffMatrix = scatteredScaleDiff + scatteredTranslationsDiff + scatteredRotationsDiffAsRadians;

        DiffData<T> modelConstraints = model->EvaluateRegularization(diffParams);
        const DiffDataMatrix<T, -1, 1> flattenedValues((int)rigGeometry->GetJointRig().NumJoints() * dof, 1, std::move(jointsDiffMatrix));


        std::vector<DiffDataMatrix<T, 3, -1>>
            vertices = rigGeometry->EvaluateWithPerMeshBlendshapes(diffToTargetTransform, flattenedValues, {}, targetIndices).MoveVertices();

        for (int i = 0; i < (int)targetVec.size(); ++i)
        {
            DiffData<T> residual = PointPointConstraintFunction<T, 3>::Evaluate(vertices[i], targetVec[i], masks[i], T(1));

            cost.Add(std::move(residual), params.p2pWeight);
        }

        cost.Add(std::move(modelConstraints), params.modelRegularization);

        return cost.CostToDiffData();
    };

    GaussNewtonSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, params.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    outputData.toTargetTransform = globalTransformVariable.Affine();
    outputData.pcaParameters = parametersVar.Value();

    return outputData;
}

// explicitly instantiate the SculptFittingOptimization classes
template class SculptFittingOptimization<float>;
template class SculptFittingOptimization<double>;


template <class T>
Eigen::VectorX<T> ExpressionParametersFittingOptimization<T>::RegisterPose(const Eigen::Matrix<T, 3, -1>& targetJointDeltas,
                                                                           const Eigen::Matrix<T, 3, -1>& targetBlendshapeDeltas,
                                                                           const Eigen::VectorX<T>& previousParams,
                                                                           const std::shared_ptr<IdentityBlendModel<T>>& model,
                                                                           const ExpressionParametersFittingParams<T>& params)
{
    CARBON_ASSERT(previousParams.size() > 0, "Optimization should have initialized previous state as input.");

    const int modelDim = model->NumVertices();

    const int numJointParams = (int)targetJointDeltas.cols();

    bool isJointsOnly = modelDim == numJointParams ? true : false;

    Eigen::Matrix<T, 3, -1> concatenatedTargets = Eigen::Matrix<T, 3, -1>::Zero(3, modelDim);
    if (isJointsOnly)
    {
        concatenatedTargets << targetJointDeltas;
    }
    else
    {
        concatenatedTargets << targetJointDeltas, targetBlendshapeDeltas;
    }


    VectorVariable<T> parametersVar = VectorVariable<T>(previousParams);
    Eigen::VectorX<T> weights = Eigen::VectorX<T>::Ones(modelDim);

    std::function<DiffData<T>(Context<T>*)> evaluationFunction = [&](Context<T>* context) {
            Cost<T> cost;

            const DiffData<T> diffParams = parametersVar.Evaluate(context);
            const DiffDataMatrix<T, 3, -1> modelValues = model->Evaluate(diffParams);

            DiffData<T> modelConstraints = model->EvaluateRegularization(diffParams);
            DiffData<T> residual = PointPointConstraintFunction<T, 3>::Evaluate(modelValues,
                                                                                concatenatedTargets,
                                                                                weights,
                                                                                T(1));


            cost.Add(std::move(residual), params.geometryWeight);
            cost.Add(std::move(modelConstraints), params.modelRegularization);

            return cost.CostToDiffData();
        };

    GaussNewtonSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, params.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
    }
    else
    {
        LOG_ERROR("could not solve optimization problem");
    }

    return parametersVar.Value();
}

// explicitly instantiate the ExpressionParametersFittingOptimization classes
template class ExpressionParametersFittingOptimization<float>;
template class ExpressionParametersFittingOptimization<double>;

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
