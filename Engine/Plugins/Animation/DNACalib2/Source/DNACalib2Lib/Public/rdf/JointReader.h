// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE JointReader {
protected:
    RDFAPI_MEMBER virtual ~JointReader();

public:
    /**
     * Get joints count.
     * @return Joint count.
     */
    virtual std::uint16_t getJointCount() const = 0;
    /**
     * Get joint name.
     * @param jointIndex Joint index.
     * @return Joint name.
     */
    virtual StringView getJointName(std::uint16_t jointIndex) const = 0;
    /**
     * Get joint color representation.
     *
     * Color is represented as RGB value, where each channel represent color intensity between 0.0 and 1.0.
     * @param jointIndex Joint index.
     * @return Joint RGB color.
     * @note Joint color is used only as a visual tool, helping with easier joint distinction.
     */
    virtual Vector3 getJointColor(std::uint16_t jointIndex) const = 0;
    /**
     * Get joint radius size.
     * @param jointIndex Joint index.
     * @return Joint radius size.
     * @note Joint radius is used only as a visual tool, helping with easier joint distinction.
     * Usually, joints that are higher in the joint hierarchy have bigger radius.
     */
    virtual float getJointRadius(std::uint16_t jointIndex) const = 0;
    /**
     * Get joint hiearachy representation.
     *
     * Joint hierarchy representation is a list of indices, where each joint position points to the index of its parent.
     * Root joint would be pointing to itself.
     * Example joint hierarchy:
     * -A
     * |->B
     * |  |->D
     * |->C
     *    |->E
     * Joint names: A, B, D, C, E
     * Joint hierarchy: 0, 0, 1, 0, 3
     * @return Joint hierarchy representation.
     */
    virtual ConstArrayView<std::uint16_t> getJointHierarchy() const = 0;
};

}  // namespace rdf
