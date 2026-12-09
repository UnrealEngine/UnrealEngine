// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE JointWriter {
protected:
    RDFAPI_MEMBER virtual ~JointWriter();

public:
    /**
     * Clears joint data.
     */
    virtual void clearJoints() = 0;
    /**
     * Set joint name.
     * @param jointIndex Joint index.
     * @param name Joint name.
     * @note Joint name has to be unique.
     */
    virtual void setJointName(std::uint16_t jointIndex, const char* name) = 0;
    /**
     * Set joint color representation.
     *
     * Color is represented as RGB value, where each channel represent color intensity between 0.0 and 1.0.
     * @param jointIndex Joint index.
     * @param color Joint RGB color.
     * @note Joint color is used only as a visual tool, helping with easier joint distinction.
     */
    virtual void setJointColor(std::uint16_t jointIndex, Vector3 color) = 0;
    /**
     * Set joint radius size.
     * @param jointIndex Joint index.
     * @param radius Joint radius size.
     * @note Joint radius is used only as a visual tool, helping with easier joint distinction.
     * Usually, joints that are higher in the joint hierarchy have bigger radius.
     */
    virtual void setJointRadius(std::uint16_t jointIndex, float radius) = 0;
    /**
     * Set joint hiearachy representation.
     *
     * Joint hierarchy representation is a list of indices, where each joint position points to index of its parent.
     * Root joint would be pointing to itself.
     * Example joint hierarchy:
     * -A
     * |->B
     * |  |->D
     * |->C
     *    |->E
     * Joint names: A, B, D, C, E
     * Joint hierarchy: 0, 0, 1, 0, 3
     * @param jointIndices Joint hierarchy representation.
     * @param count Joints count.
     */
    virtual void setJointHierarchy(const std::uint16_t* jointIndices, std::uint16_t count) = 0;
};

}  // namespace rdf
