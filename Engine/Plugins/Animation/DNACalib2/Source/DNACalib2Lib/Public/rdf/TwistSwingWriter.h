// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE TwistWriter {
protected:
    RDFAPI_MEMBER virtual ~TwistWriter();

public:
    /**
     * Clears twist parameters.
     */
    virtual void clearTwists() = 0;
    /**
     * Set the joint indices whose rotations are used to drive the twist transformation.
     * @param twistIndex
     *     The index of the parameter group whose data is being accessed.
     * @param jointIndices
     *     Array of joint indices.
     * @param count
     *     Number of joint indices in array.
     */
    virtual void setTwistInputJointIndices(std::uint16_t twistIndex, const std::uint16_t* jointIndices, std::uint16_t count) = 0;
    /**
     * Set the joint indices whose rotations are driven by the twist transformation.
     * @param twistIndex
     *     The index of the parameter group whose data is being accessed.
     * @param jointIndices
     *     Array of joint indices.
     * @param count
     *     Number of joint indices in array.
     */
    virtual void setTwistOutputJointIndices(std::uint16_t twistIndex, const std::uint16_t* jointIndices, std::uint16_t count) = 0;
};

class RDFAPI_TYPE SwingWriter {
protected:
    RDFAPI_MEMBER virtual ~SwingWriter();

public:
    /**
     * Clears swing parameters.
     */
    virtual void clearSwings() = 0;
    /**
     * Set the joint indices whose rotations are used to drive the swing transformation.
     * @param swingIndex
     *     The index of the parameter group whose data is being accessed.
     * @param jointIndices
     *     Array of joint indices.
     * @param count
     *     Number of joint indices in array.
     */
    virtual void setSwingInputJointIndices(std::uint16_t swingIndex, const std::uint16_t* jointIndices, std::uint16_t count) = 0;
    /**
     * Set the joint indices whose rotations are driven by the swing transformation.
     * @param swingIndex
     *     The index of the parameter group whose data is being accessed.
     * @param jointIndices
     *     Array of joint indices.
     * @param count
     *     Number of joint indices in array.
     */
    virtual void setSwingOutputJointIndices(std::uint16_t swingIndex, const std::uint16_t* jointIndices, std::uint16_t count) = 0;
};

}  // namespace rdf
