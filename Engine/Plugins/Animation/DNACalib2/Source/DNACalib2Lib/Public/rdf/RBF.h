// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <cstdint>

namespace rdf {

enum class JointAttributeType : std::uint16_t {
    Translation,
    Rotation,
    Scale,
    Unspecified = static_cast<std::uint16_t>(-1)
};

enum class JointAttributeRepresentation : std::uint16_t {
    Vector,
    EulerAngles,
    Quaternion,
    Unspecified = static_cast<std::uint16_t>(-1)
};

enum class RBFSolverType : std::uint16_t {
    /** The additive solver sums up contributions from each target. It's faster
        but may require more targets for a good coverage, and requires the
        normalization step to be performed for smooth results.
    */
    Additive,
    /** The interpolative solver interpolates the values from each target based
        on distance. As long as the input values are within the area bounded by
        the targets, the interpolation is well-behaved and returns weight values
        within the 0% - 100% limit with no normalization required.
        Interpolation also gives smoother results, with fewer targets than
        additive solver, but at a higher computational cost.
    */
    Interpolative,
    Unspecified = static_cast<std::uint16_t>(-1)
};

enum class RBFFunctionType : std::uint16_t {
    Gaussian,
    Exponential,
    Linear,
    Cubic,
    Quintic,
    Unspecified = static_cast<std::uint16_t>(-1)
};

enum class RBFDistanceMethod : std::uint16_t {
    // Standard n-dimensional distance measure
    Euclidean,
    // Treat inputs as quaternion
    Quaternion,
    // Treat inputs as quaternion, and find distance between rotated TwistAxis direction
    SwingAngle,
    // Treat inputs as half quaternion, and find distance between rotations around the TwistAxis direction
    TwistAngle,
    Unspecified = static_cast<std::uint16_t>(-1)
};

}  // namespace rdf
