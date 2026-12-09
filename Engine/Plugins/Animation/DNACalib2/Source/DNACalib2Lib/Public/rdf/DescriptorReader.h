// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/Descriptor.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE DescriptorReader {
protected:
    RDFAPI_MEMBER virtual ~DescriptorReader();

public:
    /**
     * Get the unit that all distance and translation values are expressed in.
     * @return Translation unit.
     */
    virtual TranslationUnit getTranslationUnit() const = 0;
    /**
     * Get the unit all angle and rotation values are expressed in.
     * @return Rotation unit.
     */
    virtual RotationUnit getRotationUnit() const = 0;
    /**
     * Get coordinate system orientation.
     *
     * Coordinate system is represented with 3 axes, X, Y and Z.
     * Direction of each axis is defined with direction that it points towards (left, right, up, down, front, back)
     * from the point of view of default camera.
     * @return Coordinate system.
     * @note
     * Unreal Engine coordinate system is defined as X front, Y right, Z up.
     * Maya coordinate system is defined as X right, Y up, Z front.
     */
    virtual CoordinateSystem getCoordinateSystem() const = 0;
    /**
     * Get the order in which rotations are applied around each axis.
     * @return Rotation sequence.
     * @note For files older than format version 1.5 the default value of xyz is returned.
     */
    virtual RotationSequence getRotationSequence() const = 0;
    /**
     * Get the direction (sign) of rotations around each axis.
     * @return Rotation sign.
     * @note For files older than format version 1.5 the default value of positive for each axis is returned.
     */
    virtual RotationSign getRotationSign() const = 0;
    /**
     * Get the winding order of face vertex indices.
     * @return Face winding order.
     * @note For files older than format version 1.5 the default value of ccw (counter-clockwise) is returned.
     */
    virtual FaceWindingOrder getFaceWindingOrder() const = 0;
    /**
     * Get predefined name for MetaHuman complexity.
     *
     * Complexity represents specific setup of raw controls and PSD network.
     * @return String representing MetaHuman complexity.
     */
    virtual StringView getDBComplexity() const = 0;
    /**
     * Get predefined name of database that MetaHuman originates from.
     * @return String representation of MetaHuman database.
     */
    virtual StringView getDBName() const = 0;
};

}  // namespace rdf
