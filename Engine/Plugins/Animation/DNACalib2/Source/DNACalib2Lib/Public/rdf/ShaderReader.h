// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/Shader.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE ShaderReader {
protected:
    RDFAPI_MEMBER virtual ~ShaderReader();

public:
    /**
     * Get shader count.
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
     * @return Shader count.
     * @see ExpressionReader
     * @see AnimatedMapReader
     */
    virtual std::uint16_t getShaderCount() const = 0;
    /**
     * Get shader name.
     * @param shaderIndex Shader index.
     * @return Shader name.
     */
    virtual StringView getShaderName(std::uint16_t shaderIndex) const = 0;
    /**
     * Get shader type.
     * @param shaderIndex Shader index.
     * @return Shader type.
     * @see ShaderType
     */
    virtual ShaderType getShaderType(std::uint16_t shaderIndex) const = 0;
    /**
     * Get shader parameter indices that correspond to given shader index.
     *
     * Each shader can contain multiple custom parameters such as shaderColor, transparencyColor, specularColor, etc.
     * Shader parameters are represented as a name (string) value (float) pair.
     * @param shaderIndex Shader index.
     * @return Array of shader parameter indices.
     */
    virtual ConstArrayView<std::uint16_t> getShaderParameterIndices(std::uint16_t shaderIndex) const = 0;
    /**
     * Get shader input indices that correspond to given shader index.
     *
     * Each shader can contain multiple shader inputs. Each shader input corresponds to particular texture map type.
     * Shader inputs are represented as a name (string) value (uint16_t) pair. Value represents texture map type index.
     * @param shaderIndex Shader index.
     * @return Array of shader input indices.
     */
    virtual ConstArrayView<std::uint16_t> getShaderInputIndices(std::uint16_t shaderIndex) const = 0;

    /**
     * Get shader parameter count.
     * @return Shader parameter count.
     */
    virtual std::uint16_t getShaderParameterCount() const = 0;
    /**
     * Get shader parameter name.
     * @param shaderParamIndex Shader parameter index.
     * @return Shader parameter name.
     */
    virtual StringView getShaderParameterName(std::uint16_t shaderParamIndex) const = 0;
    /**
     * Get shader parameter value.
     * @param shaderParamIndex Shader parameter index.
     * @return Shader parameter value.
     */
    virtual float getShaderParameterValue(std::uint16_t shaderParamIndex) const = 0;

    /**
     * Get shader input count.
     * @return Shader input count.
     */
    virtual std::uint16_t getShaderInputCount() const = 0;
    /**
     * Get shader input name.
     * @param shaderInputIndex Shader input index.
     * @return Shader input name.
     */
    virtual StringView getShaderInputName(std::uint16_t shaderInputIndex) const = 0;
    /**
     * Get shader input value that corresponds to texture map type index.
     * @param shaderInputIndex Shader input index.
     * @return Shader input texture map index.
     * @see TextureMapTypeReader
     */
    virtual std::uint16_t getShaderInputTextureMapTypeIndex(std::uint16_t shaderInputIndex) const = 0;
};

}  // namespace rdf
