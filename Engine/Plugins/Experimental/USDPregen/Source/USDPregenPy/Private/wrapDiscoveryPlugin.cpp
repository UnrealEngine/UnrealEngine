// Copyright Epic Games, Inc. All Rights Reserved.

#if USE_USD_SDK

#include "UsdPregen/discoveryPlugin.h"

#include "UsdPregen/extAssetDefinition.h"
#include "UsdPregen/discoveryOptions.h"
#include "UsdPregen/discoveryPluginRegistry.h"
#include "UsdPregen/primPermutation.h"

#include "UsdIncludesStart.h"
#include "pxr/pxr.h"
#include "pxr/base/tf/pyLock.h"
#include "pxr/base/tf/pyPolymorphic.h"
#include "pxr/base/tf/pyResultConversions.h"
#include "pxr/external/boost/python.hpp"
#include "pxr/external/boost/python/class.hpp"
#include "pxr/external/boost/python/make_constructor.hpp"
#include "pxr/external/boost/python/stl_iterator.hpp"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "UsdIncludesEnd.h"

PREGEN_NAMESPACE_USING_DIRECTIVE

using namespace pxr::pxr_boost::python;

#define MAKE_OVERRIDE_FN(RET, NAME, ARGS_DECL, ARGS_CALL, QUAL)			\
	RET default_##NAME ARGS_DECL QUAL									\
	{																	\
		return Base::NAME ARGS_CALL;									\
	}																	\
																		\
	RET NAME ARGS_DECL QUAL override									\
	{																	    \
		return this->CallVirtual<>(#NAME, &This::default_##NAME) ARGS_CALL; \
	}

namespace
{

class DiscoveryPluginWrapper
	: public DiscoveryPlugin
	, public pxr::TfPyPolymorphic<DiscoveryPlugin>
{
public:

	using This = DiscoveryPluginWrapper;
	using Base = DiscoveryPlugin;
	using Registry = DiscoveryPluginRegistry;

	static DiscoveryPluginWrapper*
	Create(uintptr_t wrapper)
	{
		return reinterpret_cast<DiscoveryPluginWrapper*>(wrapper);
	}

	DiscoveryPluginWrapper(const DiscoveryOptions& options)
		: DiscoveryPlugin(options)
	{
	}

	virtual ~DiscoveryPluginWrapper() = default;


 	void
	default_Initialize(const pxr::UsdStageConstRefPtr& stage)
	{
		return Base::Initialize(stage);
	}

	void
	Initialize(const pxr::UsdStageConstRefPtr& stage) override
	{
		return this->CallVirtual<>("Initialize", &This::default_Initialize)(stage);
	}

	pxr::SdfPath
	default_GetInitialPath() const
	{
		return Base::GetInitialPath();
	}

	pxr::SdfPath
	GetInitialPath() const override
	{
		return this->CallVirtual<>("GetInitialPath", &This::default_GetInitialPath)();
	}

	bool
	default_IsAsset(const pxr::UsdPrim& prim) const
	{
		return Base::IsAsset(prim);
	}

	bool
	IsAsset(const pxr::UsdPrim& prim) const override
	{
		return this->CallVirtual<>("IsAsset", &This::default_IsAsset)(prim);
	}

	bool
	default_PrunePrim(const pxr::UsdPrim& prim) const
	{
		return Base::PrunePrim(prim);
	}

	bool
	PrunePrim(const pxr::UsdPrim& prim) const override
	{
		return this->CallVirtual<>("PrunePrim", &This::default_PrunePrim)(prim);
	}

	ExtAssetDefinition
	default_GetAssetDefinition(const pxr::UsdPrim& prim) const
	{
		return Base::GetAssetDefinition(prim);
	}

	ExtAssetDefinition
	GetAssetDefinition(const pxr::UsdPrim& prim) const override
	{
		ExtAssetDefinition result =
			this->CallVirtual<>("GetAssetDefinition",
				&This::default_GetAssetDefinition)(prim);

		return result;
	}

	std::vector<PrimPermutation>
	default_GetPrimPermutations(const pxr::UsdPrim& prim) const
	{
		return Base::GetPrimPermutations(prim);
	}

	std::vector<PrimPermutation>
	GetPrimPermutations(const pxr::UsdPrim& prim) const override
	{
		using Vec = std::vector<PrimPermutation>;

		if (!this->GetOverride("GetPrimPermutations"))
		{
			return default_GetPrimPermutations(prim);
		}

		auto result = this->CallPureVirtual<list>("GetPrimPermutations")(prim);

		return Vec(stl_input_iterator<Vec::value_type>(result),
			stl_input_iterator<Vec::value_type>());
	}

	std::optional<pxr::SdfPathSet>
	default_GetOverrideCandidatePrimPaths(const pxr::UsdPrim& assetPrim,
		const ExtAssetDefinition* defn) const
	{
		return Base::GetOverrideCandidatePrimPaths(assetPrim, defn);
	}

	std::optional<pxr::SdfPathSet>
	GetOverrideCandidatePrimPaths(
		const pxr::UsdPrim& assetPrim,
		const ExtAssetDefinition* defn) const override
	{
		if (!this->GetOverride("GetOverrideCandidatePrimPaths"))
		{
			return default_GetOverrideCandidatePrimPaths(assetPrim, defn);
		}

		auto obj = this->CallPureVirtual<object>(
		    "GetOverrideCandidatePrimPaths")(assetPrim, defn);
		if (obj.is_none())
		{
			return std::nullopt;
		}

		pxr::SdfPathSet ret;
		stl_input_iterator<pxr::SdfPath> begin(obj), end;
		ret.insert(begin, end);
		return ret;
	}

	class FactoryFnWrapper
	{
	public:
		DiscoveryPlugin* operator()(const DiscoveryOptions& options)
		{
			if (_cls)
			{
				auto wrapper = new DiscoveryPluginWrapper(options);
				pxr::TfPyLock pyLock;
				object instance = _cls((uintptr_t)wrapper);
				incref(instance.ptr());
				initialize_wrapper(instance.ptr(), wrapper);

				return wrapper;
			}

			return nullptr;
		}

		static DiscoveryPluginRegistry::FactoryFn Register(object cls)
		{
			return FactoryFnWrapper{ cls };
		}

	private:
		FactoryFnWrapper(object cls)
			: _cls(cls)
		{
		}

		object _cls;
	};

	static void Register(object cls, const std::string& pluginName)
	{
		if (Registry::FactoryFn fn = FactoryFnWrapper::Register(cls))
		{
			Registry::GetInstance().RegisterFactory(pluginName, fn);
		}
	}
};

void _BaseInitialize(DiscoveryPlugin& plugin, object pyStage)
{
	pxr::TfPyLock lock;
	pxr::UsdStage* stage = extract<pxr::UsdStage*>(pyStage);
	pxr::UsdStageRefPtr stageRef(stage);
	plugin.Initialize(stageRef);
}

struct TokensNamespace
{
};

} // anonymous namespace

#define WRAP_TOKEN(name)							    \
	.add_static_property(#name,		                    \
	make_function(+[]() -> std::string {                \
		return DiscoveryPluginTokens::name.GetString(); \
	}))

void wrapDiscoveryPlugin()
{

	using This = DiscoveryPlugin;
	using Wrapper = DiscoveryPluginWrapper;

	class_<This, noncopyable>
		("_DiscoveryPluginBase", init<const DiscoveryOptions&>())
	    .def("Initialize", &_BaseInitialize)
	    .def("IsAsset", &This::IsAsset)
		.def("GetAssetDefinition", &This::GetAssetDefinition)
	;

	object cls =
	class_<Wrapper, noncopyable>
		("DiscoveryPlugin", no_init)
		.def("__init__", make_constructor(&Wrapper::Create))

		.def("Initialize",
			&This::Initialize,
			&Wrapper::default_Initialize)

		.def("GetInitialPath",
			&This::GetInitialPath,
			&Wrapper::default_GetInitialPath)

		.def("IsAsset",
			&This::IsAsset,
			&Wrapper::default_IsAsset)

		.def("PrunePrim",
			&This::PrunePrim,
			&Wrapper::default_PrunePrim)

		.def("GetAssetDefinition",
			&This::GetAssetDefinition,
			&Wrapper::default_GetAssetDefinition)

		.def("GetPrimPermutations",
			&This::GetPrimPermutations,
			&Wrapper::default_GetPrimPermutations,
			return_value_policy<pxr::TfPySequenceToList>())

		.def("GetOverrideCandidatePrimPaths",
			&This::GetOverrideCandidatePrimPaths,
			&Wrapper::default_GetOverrideCandidatePrimPaths)

		// .def("PropertyCanContributeToAssetOverrides",
		// 	&This::PropertyCanContributeToAssetOverrides,
		// 	&Wrapper::default_PropertyCanContributeToAssetOverrides)

		.def("GetOptions", &This::GetOptions,
			 return_internal_reference<>())

		.def("Register", &Wrapper::Register)
		.staticmethod("Register")
	;

	object tokensClass =
		class_<TokensNamespace>("Tokens", no_init)
		WRAP_TOKEN(reservedMetadataPrefix)
		WRAP_TOKEN(definitionPrefix)
		WRAP_TOKEN(initialPrim)
	;

	cls.attr("Tokens") = tokensClass;
}

#endif // USE_USD_SDK
