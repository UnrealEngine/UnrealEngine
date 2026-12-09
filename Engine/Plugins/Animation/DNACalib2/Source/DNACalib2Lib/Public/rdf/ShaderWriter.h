// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/Shader.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE ShaderWriter {
protected:
    RDFAPI_MEMBER virtual ~ShaderWriter();

public:
    /**
     * Clears shaders data.
     *
     * Shader represents how texture maps and mask are combined and activated in the shader setup.
     * Shaders can be assigned to one or multiple meshes.
     * Shader setup that is being used for MetaHuman faces can be described with following formula approximation:
     * shader_animated = sum[(base_map - anim_map_n) * region_mask * expression_activation] + base_map
     * In neutral expression only base texture maps are rendered. Some expression activations activate animated maps.
     * Animated maps can be color (blood flow) and normal (wrinkles). Single animated texture map can contain animated maps
     * for multiple expressions, where each expression will use different part of the map. When expression that drives
     * animated maps is activated, corresponding animated texture map is activated too. Texture map activation intensity
     * depends on expression activation intensity and corresponding expression mask. This setup is defined in the RDF as
     * follows: A single Expression has zero or more AnimatedMap. Each AnimatedMap corresponds to one TextureMap and zero or
     * more TextureMask.
     *
     * Class dependencies:
     * Mesh -> Shader -> ShaderInput(s) -> TextureMapType
     * Expression -> AnimatedMap(s) --> TextureMap -> TextureMapType
     *                              |-> TextureMask(s)
     * @see ExpressionWriter
     * @see AnimatedMapWriter
     */
    virtual void clearShaders() = 0;
    /**
     * Set shader name.
     * @param shaderIndex Shader index.
     * @param name Shader name.
     * @note Shader name has to be unique.
     */
    virtual void setShaderName(std::uint16_t shaderIndex, const char* name) = 0;
    /**
     * Set shader type.
     * @param shaderIndex Shader index.
     * @param shaderType Shader type.
     * @see ShaderType
     */
    virtual void setShaderType(std::uint16_t shaderIndex, ShaderType shaderType) = 0;
    /**
     * Set shader parameter indices that correspond to given shader index.
     *
     * Each shader can contain multiple custom parameters such as shaderColor, transparencyColor, specularColor, etc.
     * Shader parameters are represented as a name (string) value (float) pair.
     * @param shaderIndex Shader index.
     * @param shaderParamIndices Array of shader parameter indices.
     * @param count Shader parameters count.
     */
    virtual void setShaderParameterIndices(std::uint16_t shaderIndex,
                                           const std::uint16_t* shaderParamIndices,
                                           std::uint16_t count) = 0;
    /**
     * Set shader input indices that correspond to given shader index.
     *
     * Each shader can contain multiple shader inputs. Each shader input correspond to paricular texture map type.
     * Shader inputs are represented as a name (string) value (uint16_t) pair. Value represents texture map type index.
     * @param shaderIndex Shader index.
     * @param shaderInputIndices Array of shader input indices.
     * @param count Shader inputs count.
     */
    virtual void setShaderInputIndices(std::uint16_t shaderIndex,
                                       const std::uint16_t* shaderInputIndices,
                                       std::uint16_t count) = 0;

    /**
     * Clears shader parameters data.
     */
    virtual void clearShaderParameters() = 0;
    /**
     * Set shader parameter name.
     * @param shaderParamIndex Shader parameter index.
     * @param name Shader parameter name.
     * @note Shader parameter name should correspond to actual shader node parameter name.
     */
    virtual void setShaderParameterName(std::uint16_t shaderParamIndex, const char* name) = 0;
    /**
     * Set shader parameter value.
     * @param shaderParamIndex Shader parameter index.
     * @param value Shader parameter value.
     */
    virtual void setShaderParameterValue(std::uint16_t shaderParamIndex, float value) = 0;

    /**
     * Clears shader inputs data.
     */
    virtual void clearShaderInputs() = 0;
    /**
     * Set shader input name.
     * @param shaderInputIndex Shader input index.
     * @param name Shader input name.
     * @note Shader input name should correspond to actual shader node input name.
     */
    virtual void setShaderInputName(std::uint16_t shaderInputIndex, const char* name) = 0;
    /**
     * Set shader input value that corresponds to texture map type index.
     * @param shaderInputIndex Shader input index.
     * @param textureMapTypeIndex Texture map index.
     * @see TextureMapTypeWriter
     */
    virtual void setShaderInputTextureMapTypeIndex(std::uint16_t shaderInputIndex, std::uint16_t textureMapTypeIndex) = 0;
};

}  // namespace rdf
