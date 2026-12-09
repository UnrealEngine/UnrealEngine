// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE TwistReader {
protected:
    RDFAPI_MEMBER virtual ~TwistReader();

public:
    /**
     * The number of twist parameter groups.
     * @return Twist count.
     */
    virtual std::uint16_t getTwistCount() const = 0;
    /**
     * Get the joint indices whose rotations are used to drive the twist transformation.
     * @param twistIndex
     *     The index of the parameter group whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getTwistCount.
     * @return List of joint indices.
     */
    virtual ConstArrayView<std::uint16_t> getTwistInputJointIndices(std::uint16_t twistIndex) const = 0;
    /**
     * Get the joint indices whose rotations are driven by the twist transformation.
     * @param twistIndex
     *     The index of the parameter group whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getTwistCount.
     * @return View over the twist driven joint indices.
     */
    virtual ConstArrayView<std::uint16_t> getTwistOutputJointIndices(std::uint16_t twistIndex) const = 0;
};

class RDFAPI_TYPE SwingReader {
protected:
    RDFAPI_MEMBER virtual ~SwingReader();

public:
    /**
     * The number of swing parameter groups.
     * @return Swing count.
     */
    virtual std::uint16_t getSwingCount() const = 0;
    /**
     * Get the joint indices whose rotations are used to drive the swing transformation.
     * @param swingIndex
     *     The index of the parameter group whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getSwingCount.
     * @return List of joint indices.
     */
    virtual ConstArrayView<std::uint16_t> getSwingInputJointIndices(std::uint16_t swingIndex) const = 0;
    /**
     * Get the joint indices whose rotations are driven by the swing transformation.
     * @param swingIndex
     *     The index of the parameter group whose data is being accessed.
     * @warning
     *     The index must be less than the value returned by getSwingCount.
     * @return View over the swing driven joint indices.
     */
    virtual ConstArrayView<std::uint16_t> getSwingOutputJointIndices(std::uint16_t swingIndex) const = 0;
};

}  // namespace rdf
