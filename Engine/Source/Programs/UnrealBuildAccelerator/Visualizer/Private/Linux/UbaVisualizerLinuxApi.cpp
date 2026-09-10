// Copyright Epic Games, Inc. All Rights Reserved.
#include "UbaVisualizerLinuxApi.h"
#include <dlfcn.h>

namespace uba
{
	// All use is on the application's initialization/UI thread.
	static VisualizerLinuxLibraries* g_dispatchOwner = nullptr;
	#define UBA_API_DEFINE(Return,Name,Args) Return (*Name) Args = nullptr;
	UBA_VISUALIZER_GL_API(UBA_API_DEFINE)
	UBA_VISUALIZER_EGL_API(UBA_API_DEFINE)
	UBA_VISUALIZER_WAYLAND_API(UBA_API_DEFINE)
	UBA_VISUALIZER_WAYLAND_EGL_API(UBA_API_DEFINE)
	UBA_VISUALIZER_CURSOR_API(UBA_API_DEFINE)
	UBA_VISUALIZER_XKB_API(UBA_API_DEFINE)
	#undef UBA_API_DEFINE
	#define UBA_FT_DEFINE(Name) decltype(&::Name) Name = nullptr;
	UBA_VISUALIZER_FREETYPE_API(UBA_FT_DEFINE)
	#undef UBA_FT_DEFINE
	#define UBA_INTERFACE_DEFINE(Name) const wl_interface* Name##_interface_ptr = nullptr;
	UBA_VISUALIZER_WAYLAND_INTERFACES(UBA_INTERFACE_DEFINE)
	#undef UBA_INTERFACE_DEFINE

	bool VisualizerLinuxLibraries::Load(std::string& error)
	{
		if(m_loaded)return true;
		if(g_dispatchOwner && g_dispatchOwner!=this){error="The Linux desktop API is already owned by another host";return false;}
		Unload(); // A failed earlier attempt must not leak dlopen references.
		error.clear();
		g_dispatchOwner=this;
		static const char* names[]={"libwayland-client.so.0","libwayland-egl.so.1","libwayland-cursor.so.0",
			"libEGL.so.1","libGL.so.1","libfreetype.so.6","libxkbcommon.so.0"};
		for(unsigned i=0;i<7;++i)
		{
			m_handles[i]=dlopen(names[i],RTLD_NOW|RTLD_LOCAL);
			if(!m_handles[i])
			{
				const char* detail=dlerror();
				error=std::string("Cannot load Linux visualizer runtime library ")+names[i]+": "+(detail?detail:"unknown loader error")+
					". Install the system runtime package on the machine running the visualizer (not on the build farm).";
				return false;
			}
		}
		auto missing=[&](const char* library,const char* symbol)
		{
			error=std::string("Linux visualizer runtime ")+library+" is missing "+symbol+
				". A newer system runtime is required (Wayland client 1.20+, EGL/OpenGL 3.3).";
			return false;
		};
		#define UBA_RESOLVE(Return,Name,Args) Name=reinterpret_cast<decltype(Name)>(dlsym(m_handles[index],#Name)); if(!Name)return missing(names[index],#Name);
		unsigned index=0;
		UBA_VISUALIZER_WAYLAND_API(UBA_RESOLVE)
		index=1; UBA_VISUALIZER_WAYLAND_EGL_API(UBA_RESOLVE)
		index=2; UBA_VISUALIZER_CURSOR_API(UBA_RESOLVE)
		index=3; UBA_VISUALIZER_EGL_API(UBA_RESOLVE)
		index=6; UBA_VISUALIZER_XKB_API(UBA_RESOLVE)
		#undef UBA_RESOLVE
		#define UBA_RESOLVE_GL(Return,Name,Args) \
			Name=reinterpret_cast<decltype(Name)>(dlsym(m_handles[4],#Name)); \
			if(!Name)Name=reinterpret_cast<decltype(Name)>(eglGetProcAddress(#Name)); \
			if(!Name)return missing(names[4],#Name);
		UBA_VISUALIZER_GL_API(UBA_RESOLVE_GL)
		#undef UBA_RESOLVE_GL
		#define UBA_RESOLVE_FT(Name) Name=reinterpret_cast<decltype(Name)>(dlsym(m_handles[5],#Name)); if(!Name)return missing(names[5],#Name);
		UBA_VISUALIZER_FREETYPE_API(UBA_RESOLVE_FT)
		#undef UBA_RESOLVE_FT
		#define UBA_RESOLVE_INTERFACE(Name) Name##_interface_ptr=reinterpret_cast<const wl_interface*>(dlsym(m_handles[0],#Name "_interface")); if(!Name##_interface_ptr)return missing(names[0],#Name "_interface");
		UBA_VISUALIZER_WAYLAND_INTERFACES(UBA_RESOLVE_INTERFACE)
		#undef UBA_RESOLVE_INTERFACE
		InitializeVisualizerWaylandProtocols();
		m_loaded=true;
		return true;
	}
	VisualizerLinuxLibraries::~VisualizerLinuxLibraries()
	{
		Unload();
	}
	void VisualizerLinuxLibraries::Unload()
	{
		for(unsigned i=7;i!=0;--i)if(m_handles[i-1]){dlclose(m_handles[i-1]);m_handles[i-1]=nullptr;}
		m_loaded=false;
		if(g_dispatchOwner!=this)return;
		g_dispatchOwner=nullptr;
		#define UBA_RESET(Return,Name,Args) Name=nullptr;
		UBA_VISUALIZER_GL_API(UBA_RESET)
		UBA_VISUALIZER_EGL_API(UBA_RESET)
		UBA_VISUALIZER_WAYLAND_API(UBA_RESET)
		UBA_VISUALIZER_WAYLAND_EGL_API(UBA_RESET)
		UBA_VISUALIZER_CURSOR_API(UBA_RESET)
		UBA_VISUALIZER_XKB_API(UBA_RESET)
		#undef UBA_RESET
		#define UBA_RESET_FT(Name) Name=nullptr;
		UBA_VISUALIZER_FREETYPE_API(UBA_RESET_FT)
		#undef UBA_RESET_FT
		#define UBA_RESET_INTERFACE(Name) Name##_interface_ptr=nullptr;
		UBA_VISUALIZER_WAYLAND_INTERFACES(UBA_RESET_INTERFACE)
		#undef UBA_RESET_INTERFACE
	}
}
