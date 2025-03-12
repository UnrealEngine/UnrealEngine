// Copyright Epic Games, Inc. All Rights Reserved.
/**
 * @file ZipperClosureSolver.h
 *
 * @brief Zipper closure class and the related parameters structures
 *
 * ZipperClosureSolver can be used to close the eyes or mouths after the auto rigging procedure.
 *
 * @author Vladimir Ostojic (vladimir.ostojic@3lateral.com)
 * @date 26.09.2023.
 */

#include <nrr/ZipperClosureSolver.h>
#include <fstream>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

Configuration ZipperClosureParams::ToConfiguration() const
{
    Configuration config = { std::string("Zipper Closure Configuration"), {
        { "penetration", ConfigurationParameter(penetration) },
        { "bendingWeight", ConfigurationParameter(bendingWeight) },
        { "defModelWeight", ConfigurationParameter(defModelWeight) },
        { "closureConstraintWeight", ConfigurationParameter(closureConstraintWeight) },
        { "laplacianWeight", ConfigurationParameter(laplacianWeight) },
        { "numIterations", ConfigurationParameter(numIterations) },
        { "vertexOffsetRegularization", ConfigurationParameter(vertexOffsetRegularization) }
    } };

    return config;
}

void ZipperClosureParams::SetFromConfiguration(const Configuration& config)
{
    if (config.HasParameter("penetration"))
    {
        penetration = config["penetration"].template Value<float>();
    }
    else
    {
        LOG_WARNING("No penetration parameter in config {}", config.Name());
    }
    if (config.HasParameter("bendingWeight"))
    {
        bendingWeight = config["bendingWeight"].template Value<float>();
    }
    else
    {
        LOG_WARNING("No bendingWeight parameter in config {}", config.Name());
    }
    if (config.HasParameter("defModelWeight"))
    {
        defModelWeight = config["defModelWeight"].template Value<float>();
    }
    else
    {
        LOG_WARNING("No defModelWeight parameter in config {}", config.Name());
    }
    if (config.HasParameter("closureConstraintWeight"))
    {
        closureConstraintWeight = config["closureConstraintWeight"].template Value<float>();
    }
    else
    {
        LOG_WARNING("No smoothness parameter in config {}", config.Name());
    }
    if (config.HasParameter("laplacianWeight"))
    {
        laplacianWeight = config["laplacianWeight"].template Value<float>();
    }
    else
    {
        LOG_WARNING("No laplacianWeight parameter in config {}", config.Name());
    }
    if (config.HasParameter("numIterations"))
    {
        numIterations = config["numIterations"].template Value<int>();
    }
    else
    {
        LOG_WARNING("No numIterations parameter in config {}", config.Name());
    }
    if (config.HasParameter("vertexOffsetRegularization"))
    {
        vertexOffsetRegularization = config["vertexOffsetRegularization"].template Value<float>();
    }
    else
    {
        LOG_WARNING("No vertexOffsetRegularization parameter in config {}", config.Name());
    }
}

/**
 * @brief Setup the geometry deformation model that will be used as a reference for joints optimization.
 * @note The class will not optimize for rigid transformation
 *
 * @param[in] mesh                   - Starting mesh, used to initialize the vertex deformation model topology
 * @param[in] verticesRestPosition   - Rest position of vertices, used to initialize the vertex deformation model
 */
template <class T>
void ZipperClosureSolver<T>::SetDeformationModelVertex(const Mesh<T>& mesh, const Eigen::Matrix<T, 3, -1>& verticesRestPosition)
{
    // Create a new model to ensure reset
    m_pVertexDeformationModel = std::make_unique<DeformationModelVertex<T>>();

    // Set the topology for the constraints models
    m_pVertexDeformationModel->SetMeshTopology(mesh);

    // Set vertices positions (this will set the model offsets to zeros as well)
    m_pVertexDeformationModel->SetRestVertices(verticesRestPosition);

    // The class will not optimize the rigid transformation
    m_pVertexDeformationModel->SetRigidTransformation(Affine<T, 3, 3>());
}

/**
 * @brief Add vertex indices for a new zipper
 *
 * @param[in] lower - Indices of the lower zipper line
 * @param[in] upper - Indices of the upper zipper line
 * @param[in] name  - Zipper name
 */
template <class T>
void ZipperClosureSolver<T>::AddZipperIndices(const std::vector<int>& lower, const std::vector<int>& upper, const std::string& name)
{
    ZipperVerticesIndices zipper;

    zipper.lower = lower;
    zipper.upper = upper;

    AddZipperIndices(zipper, name);
}

template <class T>
void ZipperClosureSolver<T>::SetUpVector(const Eigen::Vector3<T>& upVector) {
    m_upVector = upVector;
}

template <class T>
const Eigen::Vector3<T>& ZipperClosureSolver<T>::GetUpVector() const
{
    return m_upVector;
}

/**
 * @brief Add vertex indices for a new zipper
 *
 * @param[in] zipper - Zipper indices packaged into ZipperVerticesIndices
 * @param[in] name  - Zipper name
 */
template <class T>
void ZipperClosureSolver<T>::AddZipperIndices(const ZipperVerticesIndices& zipper, const std::string& name)
{
    m_zippers.push_back(zipper);
    m_zipperNames.push_back(name);
}

/**
 * @brief Clears the existing zippers. Should be called when switching between eyes and mouth closure
 */
template <class T>
void ZipperClosureSolver<T>::ClearZippers() { m_zippers.clear(); }

/**
 * @brief Estimates the deformed geometry that fits the mesh with the closed zippers
 *
 * Vertex deformation model will be used internally to produce deformation constraint (vertex offset, strain, bending, Laplacian),
 * and the zipper closure constraint will be added to this. Zipper closure constraint should have larger weight than the
 * vertex deformation (e.g. 300 to 1). GaussNewtonSolver is used for optimization
 *
 * @param[in] params - Parameters used to setup the geometry deformation constraints
 * *
 * @return Deformed geometry with closed zippers
 */
template <class T>
Eigen::Matrix<T, 3, -1> ZipperClosureSolver<T>::EstimateGeometry(const ZipperClosureParams& params)
{
    // Prepare the model for evaluation
    SetDeformationModelVertexConfiguration(params);

    // Evaluation function will add a constraint for each zipper
    std::function<DiffData<T>(Context<T>*)> evaluationFunction = [&](Context<T>* context)
        {
            Cost<T> cost;

            // Evaluate the model to get the vertices from variables
            const auto [vertices, _] = m_pVertexDeformationModel->EvaluateBothStabilizedAndTransformedVertices(context);

            // Add the vertex deformation model constraints
            cost.Add(m_pVertexDeformationModel->EvaluateModelConstraints(context), params.defModelWeight);

            // Add a constrint for every zipper
            for (int i = 0; i < (int)m_zippers.size(); ++i)
            {
                CreateClosureConstraint(m_zippers[i], vertices, params.closureConstraintWeight, m_zipperNames[i], params.penetration, cost);
            }

            return cost.CostToDiffData();
        };

    // Do the optimization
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

    m_deformedVertices = m_pVertexDeformationModel->DeformedVertices();

    return m_deformedVertices;
}

/**
 * @brief Setup the joint rig optimization model
 *
 * @param[in] dnaResource        - DNA resource that is used to setup the joint optimization
 * @param[in] rigGeometry        - Rig geometry model that is used to setup the joint optimization
 * @param[in] currentRigState    - Rig state used to get the
 */
template <class T>
void ZipperClosureSolver<T>::SetJointRigOptimization(const std::shared_ptr<const RigGeometry<T>>& rigGeometry,
                                                     const typename RigGeometry<T>::State& currentRigState)
{
    m_pJointFitting = std::make_unique<JointRigFitting<T>>();
    m_pJointFitting->Setup(rigGeometry, currentRigState);
}

/**
 * @brief Optimize the joints so that the resulting mesh is the closes (w.r.t. given constraints) to the geometry with closed zippers
 *
 * @note Only the translation and rotation of the joints can be optimized, even if there are more degrees of freedom. Deltas for DOFs
 * that are not optimized will be set to zero
 *
 * @param[in] fittingMask       - Mask that selects the vertices that can be moved by the optimization
 * @param[in] params            - Joints optimization parameters
 * @param[in] dofPerJoint       - Number of degrees of freedom for joints. Used to navigate in the output array
 *
 * @return Joint deltas compared to current state of the joints
 */
template <class T>
Eigen::VectorXf ZipperClosureSolver<T>::OptimizeJoints(const VertexWeights<T>& fittingMask, const JointsFittingParams& params, int dofPerJoint)
{
    // Output is in a form of a vector that holds the difference (deltas) compared to the current state of the joints
    // Differences are calculated for joints translation and rotation
    return m_pJointFitting->Optimize(m_deformedVertices, fittingMask, params, dofPerJoint);
}

/**
 * @brief Utility function used to sort the indices of a zipper line so that the indexed vertices form a chain of closest neighbors
 * @note Must be called after the vertex deformation model was initialized
 *
 * @param[in] inputIndices        - Indices to be sorted
 * @param[in] startingVertexIndex - Index of the vertex that is the starting one
 *
 * @return Sorted array of indices
 */
template <class T>
std::vector<int> ZipperClosureSolver<T>::SortIndicesByVertexProximity(const std::vector<int>& inputIndices, int startingVertexIndex)
{
    const auto vertices = m_pVertexDeformationModel->DeformedVertices();

    std::vector<int> unsortedIndices = inputIndices;
    std::vector<int> sortedIndices;

    // Find the starting index in the unsorted indices
    auto startingIndexIter = std::find(unsortedIndices.begin(), unsortedIndices.end(), startingVertexIndex);
    int startingIndex = (int)std::distance(unsortedIndices.begin(), startingIndexIter);

    sortedIndices.push_back(unsortedIndices[startingIndex]);
    unsortedIndices.erase(unsortedIndices.begin() + startingIndex);

    while (!unsortedIndices.empty())
    {
        // Take the last vertex in the chain and find the closest one.
        Eigen::Vector3f currentVertex = vertices.col(sortedIndices.back());

        T closestDistance = std::numeric_limits<T>::max();
        int closestIndex = -1;

        // Find the closest index in the unsorted indices
        for (int i = 0; i < (int)unsortedIndices.size(); ++i)
        {
            T distance = (currentVertex - vertices.col(unsortedIndices[i])).norm();

            if (distance < closestDistance)
            {
                closestDistance = distance;
                closestIndex = i;
            }
        }

        sortedIndices.push_back(unsortedIndices[closestIndex]);
        unsortedIndices.erase(unsortedIndices.begin() + closestIndex);
    }

    return sortedIndices;
}

/**
 * @brief Used to set the parameters of vertex deformation model
 *
 * @param[in] params Parameters used for model deformation
 */
template <class T>
void ZipperClosureSolver<T>::SetDeformationModelVertexConfiguration(const ZipperClosureParams& params)
{
    // Set the DeformationModelVertex configuration
    Configuration config = m_pVertexDeformationModel->GetConfiguration();

    config["optimizePose"].Set(false);
    config["vertexOffsetRegularization"] = params.vertexOffsetRegularization;
    config["projectiveStrain"] = params.strainWeight;
    config["greenStrain"] = params.strainWeight;
    config["quadraticBending"] = params.bendingWeight;
    config["dihedralBending"] = params.bendingWeight;
    config["vertexLaplacian"] = params.laplacianWeight;

    m_pVertexDeformationModel->SetConfiguration(config);
}

/**
 * @brief Create a constraint for the input zipper and add it to existing cost
 *
 * Method is used to create a constraint for the zipper closure. It will add the constraint to the input cost.
 * To construct the constraints, zipper lines are modeled as polylines. Target for one zipper line is the middle way
 * from its control points to the closest points in the opposite polyline (this target points are packed into polylines as well)
 * Finally, the cost is created in CalculateZipConstraint (distance from control points to closest points on the target polyline)
 *
 * @param[in]  zipperIndices - Indices of vertices that form the zipper (both lower and upper zipper line)
 * @param[in]  vertices      - Position of vertices (each column is one vertex)
 * @param[in]  weight        - Constraint weight
 * @param[in]  name          - Constraint name
 * @param[out] cost          - Cost to which the constraint will be added
 */
template <class T>
void ZipperClosureSolver<T>::CreateClosureConstraint(const ZipperVerticesIndices& zipperIndices,
                                                     const DiffDataMatrix<T, 3, -1>& vertices,
                                                     const T weight,
                                                     const std::string& name,
                                                     const T penetration,
                                                     Cost<T>& cost)
{
    // To make the code easier to read
    // using GatherColumns = GatherFunction<T>::template GatherColumns<3, -1, -1>();

    // Extract vertices that form a zipper line
    const DiffDataMatrix<T, 3, -1> lowerZipVerticesDiffData = GatherFunction<T>::template GatherColumns<3, -1, -1>(vertices,
                                                                                                                   zipperIndices.lower);
    const Eigen::Matrix<T, 3, -1> lowerZipVertices = lowerZipVerticesDiffData.Matrix();

    const DiffDataMatrix<T, 3, -1> upperZipVerticesDiffData = GatherFunction<T>::template GatherColumns<3, -1, -1>(vertices,
                                                                                                                   zipperIndices.upper);
    const Eigen::Matrix<T, 3, -1> upperZipVertices = upperZipVerticesDiffData.Matrix();

    // Polylines created from vertices are used to create target lines for the opposite zipper.
    // Target line is in the middle of the upper and lower zipper
    Polyline<T, 3> lowerZipPolyLine(lowerZipVertices);
    Polyline<T, 3> upperZipPolyLine(upperZipVertices);

    Polyline<T, 3> lowerZipTarget = DetermineTargetLine(lowerZipVertices, upperZipPolyLine, true, penetration);
    CalculateZipConstraint(lowerZipVerticesDiffData, lowerZipTarget, weight, "lower_" + name, cost);

    Polyline<T, 3> upperZipTarget = DetermineTargetLine(upperZipVertices, lowerZipPolyLine, false, penetration);
    CalculateZipConstraint(upperZipVerticesDiffData, upperZipTarget, weight, "upper_" + name, cost);
}

/**
 * @brief Calculate the zipper closure constraint based on the source vertex and the target line (vertex should reach the line)
 *
 * @param[in]  src       - Source vertices to be moved to the target line
 * @param[in]  target    - Target line
 * @param[in]  weight    - Constraint cost
 * @param[in]  name      - Constraint name
 * @param[out] cost      - Cost to which the constraint will be added
 */
template <class T>
void ZipperClosureSolver<T>::CalculateZipConstraint(const DiffDataMatrix<T, 3, -1>& src,
                                                    const Polyline<T, 3>& target,
                                                    T weight,
                                                    const std::string& name,
                                                    Cost<T>& cost)
{
    // To determine a distance cost from a vertex to a line two normals are needed. Firstly, we need to find
    // a line point that is closest to the vertex. Than the vector connecting the vertex and the closest line
    // lies in a plane determined by the normal to the line point and another normal (lets call it normal2)
    // that is perpendicular to the line normal and the line direction in the closest point. Lets name the
    // vector connecting the closest point and the vertex the distance vector. Then, the cost
    // for the distance of the vertex to the line can be calculated as the sum of the squared projections
    // of the distance vector to the normal and normal2

    // For every target point (line point closes to the src vertex) save the:
    // position, normal, normal2 that is orthogonal to normal, and the correspondence weight (based on closes point confidence)
    Eigen::Matrix<T, 3, -1> targetPositions(3, src.Cols());
    Eigen::Matrix<T, 3, -1> targetPositionsNormals(3, src.Cols());
    Eigen::Matrix<T, 3, -1> targetPositionsNormals2(3, src.Cols());
    Eigen::Vector<T, -1> correspondenceWeights(src.Cols());

    Eigen::Matrix<T, 3, -1> vertices = src.Matrix();

    for (int i = 0; i < src.Cols(); ++i)
    {
        Eigen::Vector3<T> closestPoint;
        Eigen::Vector3<T> directionOfLineSegment;
        Eigen::Vector3<T> normalToLine; // a random normal

        // Find closest point, normal, direction of the line segment that contains the point, and the confidence
        T confidence;
        target.ClosestPointAndNormal(vertices.col(i), closestPoint, normalToLine, directionOfLineSegment, confidence);

        // Save the values
        targetPositions.col(i) = closestPoint;
        targetPositionsNormals.col(i) = normalToLine;
        correspondenceWeights[i] = confidence * weight;

        // normal2 is orthogonal to normal
        targetPositionsNormals2.col(i) = targetPositionsNormals.col(i).cross(directionOfLineSegment).normalized();
    }

    // Add two constraints, one for each normal
    cost.Add(PointSurfaceConstraintFunction<T, 3>::Evaluate(src, targetPositions,
                                                            targetPositionsNormals, correspondenceWeights, T(1)),
             T(1), name);

    cost.Add(PointSurfaceConstraintFunction<T, 3>::Evaluate(src, targetPositions,
                                                            targetPositionsNormals2, correspondenceWeights, T(1)),
             T(1), name + "2");
}

/**
 * @brief: Determine the target line that is in the middle of the source vertices and the destination polyline, with added penetration
 *
 * @note: It is assumed that x-direction is from the right to the left of the face, and that y-direction is upwards
 *
 * The closest point on a line to a given vertex should be above him, not the exact closest point to avoid bending to the sides.
 * Thus, to find the closest point on the polyline, the polyline is re-sampled (Catmull-Rom) and the point that is closes in
 * the x-direction to the current vertex is chosen (we know that the x-direction point form right to the left side of the face),
 * thus the closest point above the vertex.
 * To achieve better closure, a small penetration is added. This penetration is proportional to the distance to the closest zipper
 * neighbor of the vertex. Amount of penetration is dictated by m_penetration. The penetration should be in the desired movement
 * direction of the zipper (e.g. upwards for the lower zipper line), and as the function is not aware which zipper line is processed,
 * the moveUpwards (true for lower zipper) indicates the direction of the penetration
 *
 * @param[in] src            - Position of the vertices to be fitted to destination line
 * @param[in] dstIn          - Destination line
 * @param[in] moveUpwards    - Should the vertices move upwards or not (true for lower lip and lower eyelids)
 *
 * @return target line which is the middle between the source vertices and the destination line (with added penetration)
 */
template <class T>
Polyline<T, 3> ZipperClosureSolver<T>::DetermineTargetLine(const Eigen::Matrix<T, 3, -1>& src, const Polyline<T, 3>& dstIn, bool moveUpwards, T penetration)
{
    // Resample the input destination line
    CatmullRom<T, 3> resampler(dstIn.ControlPoints(), 100, false);
    const Polyline<T, 3> dst = resampler.SampledPoints();

    // Calculate the center line between the src and dst, star by taking half of the source
    Eigen::Matrix<T, 3, -1> middleLine = 0.5 * src;

    // Find the point on dst that is closest to src
    for (int i = 0; i < src.cols(); ++i)
    {
        // Find the point that is above the current one
        // NOTE: it is assumed that x-direction is from right to left of the face, and that y-direction
        // is upwards
        Eigen::Vector3<T> closestPoint;
        Eigen::Vector3<T> srcVertex = src.col(i);
        int closestIndex = 0;
        T minDIst = std::numeric_limits<T>::max();
        auto points = dst.ControlPoints();
        for (int j = 0; j < points.cols(); ++j)
        {
            if (fabs(srcVertex.x() - points.col(j).x()) < minDIst)
            {
                minDIst = fabs(srcVertex.x() - points.col(j).x());
                closestIndex = j;
            }
        }
        closestPoint = points.col(closestIndex);

        // Add half of the closest point as we already added half of src in the middleLine initialization
        middleLine.col(i) += 0.5 * closestPoint;


        // To ensure that the zipper is closed properly, we are going to add some extra offset to the target line. Offset is equal
        // to
        // m_penetation percent of the distance to the nearest neighbor point in the zipper

        // This assumes that the indices of vertices are in the order that will create a correct chain of vertices for
        // the zipper (one after the other)
        T distToPrev = (src.col(i - (i > 0 ? 1 : 0)) - srcVertex).norm();
        T distToNext = (src.col(i + (i <= src.cols() - 1 ? 1 : 0)) - srcVertex).norm();
        T distToNeighbor = std::min(distToPrev, distToNext);
        T offsetIntensity = static_cast<T>(penetration) * distToNeighbor;

        // movement shows the direction of the src point towards the target
        // if the dot with the upPointingVector is negative, then the movement is downwards
        Eigen::Vector3<T> movement = closestPoint - srcVertex;
        movement.normalize();

        Eigen::Vector3<T> offset = movement * offsetIntensity;

        // If the dot with the upPointingVector is positive (movement is upwards), and we want to move upwards,
        // then add the offset to push towards intersection. If not, than move in the opposite direction to reduce the intersection
        // NOTE: we assume that up is in the positive y direction so this can be used to determine is the movement upwards or not.
        // alternative would be to use the vertex normal to determine the valid movement direction, but that proved not to be
        // robust enough as the normal can start pointing perpendicular to the movement direction (after some iterations) which leads to
        // inconsistent results over iterations. This might be remedied with adding the offset only in the final iteration, but the approach
        // with the fixed y direction vector works
        Eigen::Vector3<T> upPointingVector = m_upVector;

        // If the dot product is too small, than move in the direction of the vertex normal as we are not sure where to move
        // based on the movement direction. Adding offset should not be skipped if the dot is too low to keep the desired
        // position of the vertices (middle line) stable
        if (upPointingVector.dot(movement) > 1e-5)
        {
            if (upPointingVector.dot(movement) * (moveUpwards ? 1 : -1) > 0)
            {
                middleLine.col(i) += offset;
            }
            else
            {
                middleLine.col(i) -= offset;
            }
        }
    }

    return Polyline<T, 3>(middleLine);
}

/**
 * @brief Setup the closer
 * @note Existing zippers will be cleared
 *
 * Method just saves the needed resources and resets the existing zippers
 *
 * @param[in] dnaResource - reader if the DNA file, used to setup the joints optimization
 * @param[in] pRigGeometry - Rig geometry, used to setup the joints optimization
 * @param[in] mesh - Mesh to be deformed, used to setup the vertices position optimization
 * @param[in] verticesRestPosition - Rest position of vertices, used to setup the vertices position optimization
 */
template <class T>
void ZippperCloser<T>::Setup(std::shared_ptr<RigGeometry<T>> pRigGeometry,
                             const Mesh<T>& mesh,
                             const Eigen::Matrix<T, 3,
                                                 -1>& verticesRestPosition)
{
    m_spRigGeometry = pRigGeometry;
    m_mesh = mesh;
    m_verticesRestPosition = verticesRestPosition;

    ClearZippers();
}

/**
 * @brief Add a new pair of vertex indices that make a zipper
 *
 * @param[in] lowerZipperIndices - indices of vertices that make the lower part of the zipper
 * @param[in] upperZipperIndices - indices of vertices that make the upper part of the zipper
 * @param[in] zipperName         - name of the zipper
 */
template <class T>
void ZippperCloser<T>::AddZippersIndices(const std::vector<int>& lowerZipperIndices, const std::vector<int>& upperZipperIndices, std::string zipperName)
{
    ZipperVerticesIndices zipper;
    zipper.lower = lowerZipperIndices;
    zipper.upper = upperZipperIndices;

    AddZippersIndices(zipper, zipperName);
}

/**
 * @brief Add a new pair of vertex indices that make a zipper
 *
 * @param[in] zipper        - structure holding the indices of the vertices that represent a zipper
 * @param[in] zipperName    - name of the zipper
 */
template <class T>
void ZippperCloser<T>::AddZippersIndices(const ZipperVerticesIndices& zipper, std::string zipperName)
{
    m_zippers.push_back(zipper);
    m_zipperNames.push_back(zipperName);
}

/**
 * @brief Clear the existing zippers
 */
template <class T>
void ZippperCloser<T>::ClearZippers()
{
    m_zippers.clear();
    m_zipperNames.clear();
}

/**
 * @brief Evaluate the joint deltas and geometry deformation that corresponds to zippers being closed
 *
 * Firstly the geometry will be deformed to close the zippers, afterwards the joints will be
 * fitted to this target geometry
 *
 * @param[in] vertexDeformationParams   - parameter used to control the geometry deformation
 * @param[in] jointsMatchingParams      - parameter used to control the joints deformation
 * @param[in] currentRigState           - current rig state used for joints deformation
 * @param[in] fittingMask               - mask used to select/unselect vertices for joints fitting
 *
 * @return Tuple that contains the joint deltas and the deformed geometry
 */
template <class T>
std::tuple<Eigen::Matrix<T, 3, -1>, Eigen::VectorXf> ZippperCloser<T>::EvaluateClosure(const ZipperClosureParams& vertexDeformationParams,
                                                                                       const JointsFittingParams& jointsMatchingParams,
                                                                                       const typename RigGeometry<T>::State& currentRigState,
                                                                                       const VertexWeights<T>& fittingMask,
                                                                                       const Eigen::Vector3<T>& upVector)
{
    // Deform the geometry to close the zippers. This call will reset the underlying ZipperClosureSolver
    Eigen::Matrix<T, 3, -1> deformedGeometry = EvaluateClosureGeometry(vertexDeformationParams, upVector);

    // Set up the joints fitting and fit
    m_upZipperClosureSolver->SetJointRigOptimization(m_spRigGeometry, currentRigState);
    Eigen::VectorXf jointDeltas = m_upZipperClosureSolver->OptimizeJoints(fittingMask, jointsMatchingParams);

    return { deformedGeometry, jointDeltas };
}

/**
 * @brief Evaluate the geometry deformation that corresponds to zippers being closed
 *
 * Resets the zipper closure solver and deforms the geometry
 *
 * @param[in] vertexDeformationParams   - parameter used to control the geometry deformation
 *
 * @return Deformed geometry
 */
template <class T>
Eigen::Matrix<T, 3, -1> ZippperCloser<T>::EvaluateClosureGeometry(const ZipperClosureParams& vertexDeformationParams,
                                                                  const Eigen::Vector3<T>& upVector)
{
    // reset the solver and set it up
    m_upZipperClosureSolver = std::make_unique<ZipperClosureSolver<T>>();

    m_upZipperClosureSolver->SetDeformationModelVertex(m_mesh, m_verticesRestPosition);
    m_upZipperClosureSolver->SetUpVector(upVector);

    // Add the zippers to the solver
    for (int i = 0; i < (int)m_zippers.size(); ++i)
    {
        m_upZipperClosureSolver->AddZipperIndices(m_zippers[i], m_zipperNames[i]);
    }

    return m_upZipperClosureSolver->EstimateGeometry(vertexDeformationParams);
}

/**
 * @brief Adds the indices of the vertices that make the zipper
 *
 * @param[in] rightEyeLowerZipperIndices - indices of the lower part of the right eye zipper
 * @param[in] rightEyeUpperZipperIndices - indices of the upper part of the right eye zipper
 * @param[in] leftEyeLowerZipperIndices  - indices of the lower part of the left eye zipper
 * @param[in] leftEyeUpperZipperIndices  - indices of the upper part of the left eye zipper
 * @param[in] rightEyeZipperName         - right eye zipper name
 * @param[in] leftEyeZipperName          - left eye zipper name
 */
template <class T>
void EyeCloser<T>::SetEyelidIndices(const std::vector<int>& rightEyeLowerZipperIndices,
                                    const std::vector<int>& rightEyeUpperZipperIndices,
                                    const std::vector<int>& leftEyeLowerZipperIndices,
                                    const std::vector<int>& leftEyeUpperZipperIndices,
                                    std::string rightEyeZipperName,
                                    std::string leftEyeZipperName)
{
    ZipperVerticesIndices rightEyeZipper;
    rightEyeZipper.lower = rightEyeLowerZipperIndices;
    rightEyeZipper.upper = rightEyeUpperZipperIndices;

    ZipperVerticesIndices leftEyeZipper;
    leftEyeZipper.lower = leftEyeLowerZipperIndices;
    leftEyeZipper.upper = leftEyeUpperZipperIndices;

    this->AddZippersIndices(rightEyeZipper, rightEyeZipperName);
    this->AddZippersIndices(leftEyeZipper, leftEyeZipperName);
}

/**
 * @brief Adds the indices of the vertices that make the zipper
 *
 * @param[in] lowerZipperIndices    - indices of the lower part of the zipper
 * @param[in] upperZipperIndices    - indices of the upper part of the zipper
 * @param[in] zipperName            - name of the zipper
 */
template <class T>
void LipsCloser<T>::SetLipsIndices(const std::vector<int>& lowerZipperIndices, const std::vector<int>& upperZipperIndices, std::string zipperName)
{
    ZipperVerticesIndices zipper;
    zipper.lower = lowerZipperIndices;
    zipper.upper = upperZipperIndices;

    this->AddZippersIndices(zipper, zipperName);
}

/**
 * @brief Utility function for reading zipper line indices from a json file
 *
 * @param[in] pathToJson - path to json file
 * @param[in] zipperName - zipper line name
 *
 * @return Zipper indices that were read from json file
 */
std::vector<int> ReadZipperFromJson(const std::string pathToJson, const std::string zipperName)
{
    std::ifstream jsonFile(pathToJson);
    std::ostringstream filecontent;
    filecontent << jsonFile.rdbuf();
    const TITAN_NAMESPACE::JsonElement json = TITAN_NAMESPACE::ReadJson(filecontent.str());

    const std::vector<JsonElement>& indicesJsonElements = json[zipperName].Array();

    std::vector<int> zipperIndices;
    zipperIndices.reserve(indicesJsonElements.size());
    for (const auto& item : indicesJsonElements)
    {
        zipperIndices.push_back(item.Get<int>());
    }

    return zipperIndices;
}

template class ZipperClosureSolver<float>;
template class ZippperCloser<float>;
template class EyeCloser<float>;
template class LipsCloser<float>;

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
