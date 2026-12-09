// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Control.h"
#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE ControlWriter {
protected:
    RDFAPI_MEMBER virtual ~ControlWriter();

public:
    /**
     * Clears GUI controls data.
     */
    virtual void clearGUIControls() = 0;
    /**
     * Set GUI control name.
     * @param guiControlIndex GUI control index.
     * @param name GUI control name.
     * @note GUI control name has to be unique.
     */
    virtual void setGUIControlName(std::uint16_t guiControlIndex, const char* name) = 0;
    /**
     * Set GUI control minimum value.
     * @param guiControlIndex GUI control index.
     * @param fromValue GUI control from value.
     * @note 'From value' is usually 0.0 if control drives single expression or -1.0 if control is used to drive two
     * expressions.
     */
    virtual void setGUIControlFromValue(std::uint16_t guiControlIndex, float fromValue) = 0;
    /**
     * Set GUI control maximum value.
     * @param guiControlIndex GUI control index.
     * @param toValue GUI control to value.
     * @note 'To value' is usually 1.0.
     */
    virtual void setGUIControlToValue(std::uint16_t guiControlIndex, float toValue) = 0;

    /**
     * Clears controls data.
     *
     * Controls are always mapped to a single expression, usually from 0.0 to 1.0, and they represent the amount of expression
     * activation.
     */
    virtual void clearControls() = 0;
    /**
     * Set control name.
     * @param controlIndex Control index.
     * @param name Control name.
     * @note Control name has to be unique.
     */
    virtual void setControlName(std::uint16_t controlIndex, const char* name) = 0;
    /**
     * Set control type.
     * @param controlIndex Control index.
     * @param type Control type.
     */
    virtual void setControlType(std::uint16_t controlIndex, ControlType type) = 0;
    /**
     * Set indication if control is being exported to the rig.
     *
     * This indicates if given control should be exported to the DNA file.
     * @param controlIndex Control index.
     * @param isExportedToRig Boolean indicating if control is being exported.
     */
    virtual void setControlExportedToRig(std::uint16_t controlIndex, bool isExportedToRig) = 0;
    /**
     * Set control minimum value.
     * @param controlIndex Control index.
     * @param fromValue Control from value.
     * @note 'From value' is usually 0.0.
     */
    virtual void setControlFromValue(std::uint16_t controlIndex, float fromValue) = 0;
    /**
     * Set control maximum value.
     * @param controlIndex Control index.
     * @param toValue Control to value.
     * @note 'To value' is usually 1.0.
     */
    virtual void setControlToValue(std::uint16_t controlIndex, float toValue) = 0;

    /**
     * Clears GUI to raw controls mapping data.
     *
     * GUI controls are mapped to raw controls. Single GUI control can drive multiple expressions, while raw control always
     * drives exactly one expression. GUI to raw control mapping maps different expression activation ranges from GUI to raw.
     * Mapping is represented with a linear function (4 floats), defined with an X axis range (from and to value), slope and Y
     * axis cut. Y = slope * X + cut.
     * @note Usually, GUI controls that drive single expressions would map on raw controls 1:1, with range from 0.0 to 1.0.
     * GUI controls that drive multiple (two) expressions would usually map one expression from 0.0 to -1.0, and another from
     * 0.0 to 1.0.
     */
    virtual void clearGUIToRaw() = 0;
    /**
     * Set GUI (input) control index for given mapping index.
     * @param mappingIndex Mapping index.
     * @param inputIndex GUI (input) control index.
     */
    virtual void setGUIToRawInputIndex(std::uint16_t mappingIndex, std::uint16_t inputIndex) = 0;
    /**
     * Set raw (output) control index for given mapping index.
     * @param mappingIndex Mapping index.
     * @param inputIndex Raw (output) control index.
     */
    virtual void setGUIToRawOutputIndex(std::uint16_t mappingIndex, std::uint16_t outputIndex) = 0;
    /**
     * Set mapping function X axis range start.
     * @param mappingIndex Mapping index.
     * @param fromValue GUI (input) control from value.
     */
    virtual void setGUIToRawFromValue(std::uint16_t mappingIndex, float fromValue) = 0;
    /**
     * Set mapping function X axis range end.
     * @param mappingIndex Mapping index.
     * @param toValue GUI (input) control to value.
     */
    virtual void setGUIToRawToValue(std::uint16_t mappingIndex, float toValue) = 0;
    /**
     * Get mapping function slope.
     * @param mappingIndex Mapping index.
     * @param slopeValue Linear function slope.
     */
    virtual void setGUIToRawSlopeValue(std::uint16_t mappingIndex, float slopeValue) = 0;
    /**
     * Get mapping function cut.
     * @param mappingIndex Mapping index.
     * @param cutValue Linear function cut.
     */
    virtual void setGUIToRawCutValue(std::uint16_t mappingIndex, float cutValue) = 0;
};

}  // namespace rdf
