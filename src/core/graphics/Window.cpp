/*
 * Copyright (C) 2020, Inria
 * GRAPHDECO research group, https://team.inria.fr/graphdeco
 * All rights reserved.
 *
 * This software is free for non-commercial, research and evaluation use 
 * under the terms of the LICENSE.md file.
 *
 * For inquiries contact sibr@inria.fr and/or George.Drettakis@inria.fr
 */



#include "core/graphics/Input.hpp"
#include "core/graphics/Window.hpp"
#include "core/graphics/RenderUtility.hpp"

#include "imgui/imgui.cpp" // needed for loading ini settings
#include "imgui/imgui.h"
#include "imgui_impl_glfw_gl3.h"

#include <regex>
#ifdef GLEW_EGL
#include <EGL/eglext.h>
#include <cstdlib>
#endif

namespace sibr
{
	int Window::contextId = -1;

	static void glfwErrorCallback(int error, const char* description)
	{
		SIBR_ERR << description << std::endl;
	}

	static void glErrorCallback(GLenum src, GLenum type, GLuint id, GLenum severity, GLsizei size, const GLchar* str, const void* user) {
		// For now we only log errors, and we ignore severity.
		if(type != GL_DEBUG_TYPE_ERROR) {
			//SIBR_LOG << "[API]" << "(" << src << "," << type << "," << id << "," << severity << "): " << std::string(str, size) << std::endl;
			return;
		}
		std::string errStr;
		switch(src) {
		case GL_DEBUG_SOURCE_API:
			errStr = "[API] ";
			break;
		case GL_DEBUG_SOURCE_SHADER_COMPILER:
			errStr = "[Shader] ";
			break;
		case GL_DEBUG_SOURCE_THIRD_PARTY:
			errStr = "[3rd party] ";
			break;
		case GL_DEBUG_SOURCE_APPLICATION:
			errStr = "[Application] ";
			break;
		case GL_DEBUG_SOURCE_OTHER:
			errStr = "[Other] ";
			break;
		default:
			break;
		}

		const std::string errStr2(str, size);

		SIBR_ERR << "OpenGL: " << errStr << errStr2 << std::endl;
	
	}

	static void glfwKeyboardCallback(GLFWwindow* window, int key, int scancode, int action, int mods)
	{
		key = (std::max)(0, key);

		// We only pass the key input to our code if the interface isn't currently using it.
		if (!ImGui::GetIO().WantCaptureKeyboard) {
			if (action == GLFW_PRESS) {
				sibr::Input::global().key().press((sibr::Key::Code)key);
			} else if (action == GLFW_RELEASE) {
				sibr::Input::global().key().release((sibr::Key::Code)key);
			}
		} else {
			sibr::Input::global() = sibr::Input();
		}
		ImGui_ImplGlfw_KeyCallback(window, key, scancode, action, mods);
	}

	static void glfwResizeCallback(GLFWwindow* window, int w, int h)
	{
		void* userptr = glfwGetWindowUserPointer(window);
		Window* win = reinterpret_cast<Window*>(userptr);
		
		// TT : should be the right thing to do, but might break some old stuff
		win->viewport(Viewport(0.f, 0.f, (float)(w), (float)(h)));
	}

	static void glfwCursorPosCallback(GLFWwindow* /*window*/, double x, double y)
	{
		// We  pass the mouse position to our code iff the interface doesn't need it.
		if (!ImGui::GetIO().WantCaptureMouse) {
			sibr::Input::global().mousePosition(Vector2i((int)x, (int)y));
		} else {
			sibr::Input::global() = sibr::Input();
		}
		
	}

	static void glfwMouseButtonCallback(GLFWwindow* window, int button, int action, int mods)
	{
		// We only pass the mouse input to our code if the interface isn't currently using it.
		if (!ImGui::GetIO().WantCaptureMouse) {
			if (action == GLFW_PRESS) {
				sibr::Input::global().mouseButton().press((sibr::Mouse::Code)button);
			} else if (action == GLFW_RELEASE) {
				sibr::Input::global().mouseButton().release((sibr::Mouse::Code)button);
			}
		} else {
			// We have to pass release events in the case where we pressed while inside our views, and released outside.
			if(sibr::Input::global().mouseButton().isActivated((sibr::Mouse::Code)button)) {
				sibr::Input::global().mouseButton().release((sibr::Mouse::Code)button);
			}
		}
		
		ImGui_ImplGlfw_MouseButtonCallback(window, button, action, mods);
	}

	static void glfwMouseScrollCallback(GLFWwindow* window, double x, double y)
	{
		sibr::Input::global().mouseScroll(y);
		ImGui_ImplGlfw_ScrollCallback(window, x, y);
	}
	///////////////////////////////////////////////////////////////////////////

	static int windowCounter = 0;
	static bool glfwBackendInitialized = false;

#ifdef GLEW_EGL
	static bool hasDisplayServerEnvironment()
	{
		const char* display = std::getenv("DISPLAY");
		if (display != nullptr && display[0] != '\0') {
			return true;
		}
		const char* waylandDisplay = std::getenv("WAYLAND_DISPLAY");
		return waylandDisplay != nullptr && waylandDisplay[0] != '\0';
	}

	static bool shouldUseDirectHeadlessEGL(const WindowArgs& args)
	{
		return args.offscreen && !hasDisplayServerEnvironment();
	}

	static EGLDisplay createHeadlessEGLDisplay()
	{
		auto queryDevices = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(eglGetProcAddress("eglQueryDevicesEXT"));
		auto getPlatformDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));

		if (queryDevices != nullptr && getPlatformDisplay != nullptr) {
			EGLDeviceEXT devices[8] = {};
			EGLint deviceCount = 0;
			if (queryDevices(8, devices, &deviceCount) == EGL_TRUE) {
				for (EGLint deviceIndex = 0; deviceIndex < deviceCount; ++deviceIndex) {
					EGLDisplay display = getPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, devices[deviceIndex], nullptr);
					if (display != EGL_NO_DISPLAY) {
						return display;
					}
				}
			}
		}

#ifdef EGL_PLATFORM_SURFACELESS_MESA
		if (getPlatformDisplay != nullptr) {
			EGLDisplay display = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
			if (display != EGL_NO_DISPLAY) {
				return display;
			}
		}
#endif

		return eglGetDisplay(EGL_DEFAULT_DISPLAY);
	}
#endif

	/*static*/ bool			Window::contextIsRunning( void )
	{
		return windowCounter > 0;
	}

	Window::AutoInitializer::AutoInitializer( const WindowArgs & args )
		: _useGUI(!args.no_gui && !args.offscreen)
#ifdef GLEW_EGL
		, _useGLFWBackend(!shouldUseDirectHeadlessEGL(args))
#else
		, _useGLFWBackend(true)
#endif
	{
		if (windowCounter == 0)
		{
			if (_useGLFWBackend) {
				SIBR_LOG << "Initialization of GLFW" << std::endl;
				glfwSetErrorCallback(glfwErrorCallback);

#ifdef GLFW_PLATFORM_NULL
				if (args.offscreen) {
					glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
				}
#endif

				if (!glfwInit()) {
					SIBR_ERR << "cannot init glfw" << std::endl;
				}
				glfwBackendInitialized = true;
				if (!args.offscreen) {
					sibr::Input::global().key().clearStates();
				}
			} else {
				SIBR_LOG << "Initialization of direct headless EGL" << std::endl;
			}
		}
		++windowCounter;
	}

	Window::AutoInitializer::~AutoInitializer( void )
	{
		--windowCounter;
		if (windowCounter == 0)
		{
			if (_useGUI && glfwBackendInitialized) {
				ImGui_ImplGlfwGL3_Shutdown();	/// \todo TODO: not sure if safe with multi-context
				ImGui::DestroyContext();
			}
			if (glfwBackendInitialized) {
				glfwSetErrorCallback(nullptr);
				SIBR_LOG << "Deinitialization of GLFW" << std::endl;
				glfwTerminate();
				glfwBackendInitialized = false;
			}
		}
	}

	Window::Window(uint w, uint h, const std::string& title, const WindowArgs & args, const std::string& defaultSettingsFilename) 
		: _hiddenInit(args), _useGUI(!args.no_gui && !args.offscreen), _shouldClose(false) 
	{
		setup(w, h, title, args, defaultSettingsFilename);

		if (!(args.fullscreen) && _glfwWin) {
			glfwSetWindowPos(_glfwWin.get(), 200, 200);
		}
	}

	Window::Window(const std::string& title, const WindowArgs & args, const std::string& defaultSettingsFilename)
		: Window(args.win_width, args.win_height, title, args, defaultSettingsFilename)
	{
	}

	Window::Window(const std::string& title, const sibr::Vector2i & margins, const WindowArgs & args, const std::string& defaultSettingsFilename)
		: _hiddenInit(args), _useGUI(!args.no_gui && !args.offscreen), _shouldClose(false)
	{
		sibr::Vector2i winSize;
		if (args.offscreen) {
			winSize = sibr::Vector2i(args.win_width, args.win_height);
		}
		else {
			winSize = desktopSize();
		}

		setup(winSize.x() - 2*margins.x(), winSize.y() - 2*margins.y(), title, args, defaultSettingsFilename);

		if (!(args.fullscreen) && _glfwWin) {
			glfwSetWindowPos(_glfwWin.get(), margins.x(), margins.y());
		}
	}

	Window::~Window()
	{
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			eglMakeCurrent(_eglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
			if (_eglContext != EGL_NO_CONTEXT) {
				eglDestroyContext(_eglDisplay, _eglContext);
				_eglContext = EGL_NO_CONTEXT;
			}
			if (_eglSurface != EGL_NO_SURFACE) {
				eglDestroySurface(_eglDisplay, _eglSurface);
				_eglSurface = EGL_NO_SURFACE;
			}
			if (_eglDisplay != EGL_NO_DISPLAY) {
				eglTerminate(_eglDisplay);
				_eglDisplay = EGL_NO_DISPLAY;
			}
		}
#endif
	}

	void Window::swapBuffer(void) {
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			glFlush();
			eglSwapBuffers(_eglDisplay, _eglSurface);
			return;
		}
#endif
		if (_useGUI) {
			glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, -1, "ImGui interface");
			ImGui::Render();
			ImGui_ImplGlfwGL3_RenderDrawData(ImGui::GetDrawData());
			glPopDebugGroup();
		}
		glfwSwapBuffers(_glfwWin.get());
		if (_useGUI)
			ImGui_ImplGlfwGL3_NewFrame();
	}

	void Window::resetSettingsToDefault() {
		std::string iniFilename = ImGui::GetIO().IniFilename;
		if(iniFilename != "" && fileExists(iniFilename)) {
			if(remove(iniFilename.c_str()))
				SIBR_WRG << "Settings file " << iniFilename << " was not removed due to an error." << std::endl;
			else
				SIBR_LOG << "Settings file " << iniFilename << " was removed successfully." << std::endl;
		}
		else {
			SIBR_WRG << "Settings file " << iniFilename << " not found." << std::endl;
		}

		ImGuiContext& g = *ImGui::GetCurrentContext();

		for (int i = 0; i < g.SettingsWindows.Size; i++)
				IM_DELETE(g.SettingsWindows[i].Name);

		g.SettingsWindows.clear();

		loadSettings();

		for (ImGuiWindow * window: g.Windows) {
			if (ImGuiWindowSettings* settings = ImGui::FindWindowSettings(window->ID)) {
				SetWindowPos(window, settings->Pos, ImGuiCond_Always);
				SetWindowSize(window, settings->Size, ImGuiCond_Always);
				SetWindowCollapsed(window, settings->Collapsed, ImGuiCond_Always);
			}
		}
	}

	void Window::loadSettings() {
		// Load defaults from core
		LoadIniSettingsFromDisk(std::string(getResourcesDirectory() + "/core/" + _defaultImguiSettingsFilename).c_str());
		
		// Load defaults from Window constructor
		if(fileExists(_windowImguiSettingsFilename))
			LoadIniSettingsFromDisk(_windowImguiSettingsFilename.c_str());

		// Load user specific settings for this particular window
		LoadIniSettingsFromDisk(ImGui::GetIO().IniFilename);
	}

	void Window::setup(int width, int height, const std::string& title, const WindowArgs & args, const std::string& defaultSettingsFilename) {
		// IMPORTANT NOTE: if you got compatibility problem with old opengl function,
		// try to load compat 3.2 instead of core 4.2

		_size = Vector2i(width, height);
		_position = Vector2i(0, 0);

#ifdef GLEW_EGL
		if (shouldUseDirectHeadlessEGL(args)) {
			_usesHeadlessEGL = true;
			_eglDisplay = createHeadlessEGLDisplay();
			if (_eglDisplay == EGL_NO_DISPLAY) {
				SIBR_ERR << "failed to get EGL display for headless rendering" << std::endl;
			}

			EGLint eglMajor = 0;
			EGLint eglMinor = 0;
			if (!eglInitialize(_eglDisplay, &eglMajor, &eglMinor)) {
				SIBR_ERR << "failed to initialize EGL for headless rendering" << std::endl;
			}
			if (!eglBindAPI(EGL_OPENGL_API)) {
				SIBR_ERR << "failed to bind OpenGL API for headless EGL" << std::endl;
			}

			const EGLint configAttribs[] = {
				EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
				EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
				EGL_RED_SIZE, 8,
				EGL_GREEN_SIZE, 8,
				EGL_BLUE_SIZE, 8,
				EGL_ALPHA_SIZE, 8,
				EGL_DEPTH_SIZE, 24,
				EGL_STENCIL_SIZE, 8,
				EGL_NONE
			};

			EGLConfig config = nullptr;
			EGLint configCount = 0;
			if (!eglChooseConfig(_eglDisplay, configAttribs, &config, 1, &configCount) || configCount == 0) {
				SIBR_ERR << "failed to choose EGL config for headless rendering" << std::endl;
			}

			const EGLint surfaceAttribs[] = {
				EGL_WIDTH, width,
				EGL_HEIGHT, height,
				EGL_NONE
			};
			_eglSurface = eglCreatePbufferSurface(_eglDisplay, config, surfaceAttribs);
			if (_eglSurface == EGL_NO_SURFACE) {
				SIBR_ERR << "failed to create EGL pbuffer surface for headless rendering" << std::endl;
			}

			auto tryCreateContext = [&](const EGLint* attrs) -> bool {
				_eglContext = eglCreateContext(_eglDisplay, config, EGL_NO_CONTEXT, attrs);
				return _eglContext != EGL_NO_CONTEXT;
			};

			const EGLint contextAttribs45Compat[] = {
				EGL_CONTEXT_MAJOR_VERSION, 4,
				EGL_CONTEXT_MINOR_VERSION, 5,
				EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT,
				EGL_NONE
			};
			const EGLint contextAttribs45[] = {
				EGL_CONTEXT_MAJOR_VERSION, 4,
				EGL_CONTEXT_MINOR_VERSION, 5,
				EGL_NONE
			};
			const EGLint contextAttribs43[] = {
				EGL_CONTEXT_MAJOR_VERSION, 4,
				EGL_CONTEXT_MINOR_VERSION, 3,
				EGL_NONE
			};
			const EGLint contextAttribsFallback[] = { EGL_NONE };

			if (!tryCreateContext(contextAttribs45Compat)
				&& !tryCreateContext(contextAttribs45)
				&& !tryCreateContext(contextAttribs43)
				&& !tryCreateContext(contextAttribsFallback)) {
				SIBR_ERR << "failed to create EGL OpenGL context for headless rendering" << std::endl;
			}
		} else
#endif
		{
			glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
			glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
			glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_COMPAT_PROFILE);

#ifdef GLEW_EGL
			glfwWindowHint(GLFW_CONTEXT_CREATION_API, (args.offscreen) ?
										GLFW_EGL_CONTEXT_API :
										GLFW_NATIVE_CONTEXT_API);
#else
			if(args.offscreen) SIBR_WRG << "Offscreen enabled without EGL implementation. Using native context (Offscreen might run into issues if no real display is available)." << std::endl;
#endif

			glfwWindowHint(GLFW_RED_BITS, 8);
			glfwWindowHint(GLFW_GREEN_BITS, 8);
			glfwWindowHint(GLFW_BLUE_BITS, 8);
			glfwWindowHint(GLFW_ALPHA_BITS, 8);
			glfwWindowHint(GLFW_DEPTH_BITS, 24);
			glfwWindowHint(GLFW_STENCIL_BITS, 8);

			if (args.offscreen) {
				glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
			}

			_glfwWin = GLFWwindowptr(
				glfwCreateWindow(
					width, height, title.c_str(),
					(args.fullscreen && !args.offscreen) ? glfwGetPrimaryMonitor() : NULL
					, NULL ),
				glfwDestroyWindow
			);

			if (_glfwWin == nullptr)
				SIBR_ERR << "failed to create a glfw window (is your graphics driver updated ?)" << std::endl;
		}

		makeContextCurrent();

		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);

		GLint major = 0;
		GLint minor = 0;
		glGetIntegerv(GL_MAJOR_VERSION, &major);
		glGetIntegerv(GL_MINOR_VERSION, &minor);
		SIBR_LOG << "OpenGL Version: " << glGetString(GL_VERSION)
			<< "[major: " << major << ", minor: " << minor << "]" << std::endl;

		glewExperimental = GL_TRUE;
		GLenum err = glewInit();
#ifdef GLEW_EGL
		if (err != GLEW_OK && (!args.offscreen ))
#else
		if (err != GLEW_OK)
#endif
			SIBR_ERR << "cannot initialize GLEW (used to load OpenGL function)" << std::endl;
		(void)glGetError();

		viewport(Viewport(0.f, 0.f, (float)width, (float)height));

		if (_glfwWin) {
			glfwSetWindowUserPointer(_glfwWin.get(), this);
			_size = size();
			_useVSync = args.vsync;
			glfwSwapInterval(args.vsync);
			glfwSetKeyCallback(_glfwWin.get(), glfwKeyboardCallback);
			glfwSetScrollCallback(_glfwWin.get(), glfwMouseScrollCallback);
			glfwSetMouseButtonCallback(_glfwWin.get(), glfwMouseButtonCallback);
			glfwSetCursorPosCallback(_glfwWin.get(), glfwCursorPosCallback);
			glfwSetWindowSizeCallback(_glfwWin.get(), glfwResizeCallback);
		} else {
			_useVSync = false;
		}

		if(args.gl_debug) {
			glEnable(GL_DEBUG_OUTPUT);
			glDebugMessageCallback(glErrorCallback, nullptr);
		}

		if(_useGUI) {
			++Window::contextId;
			ImGui::CreateContext();
			ImGui_ImplGlfwGL3_Init(_glfwWin.get(), false);
			glfwSetCharCallback(_glfwWin.get(), ImGui_ImplGlfw_CharCallback);
			ImGui_ImplGlfwGL3_NewFrame();
			_windowImguiSettingsFilename = defaultSettingsFilename;
			std::string iniFilename = std::string(getAppDataDirectory() + "/" + std::regex_replace(title, std::regex("[^0-9A-Za-z\-_]"), "_") + ".ini").c_str();
			char* iniFilenameCStr = new char[iniFilename.length()+1];
			strcpy(iniFilenameCStr, iniFilename.c_str());
			ImGui::GetIO().IniFilename = iniFilenameCStr;
			loadSettings();
		}

		if(!args.offscreen && _glfwWin) {
			_oldPosition = position();
			_oldSize = size();
			int widthmm, heightmm;
			glfwGetMonitorPhysicalSize(glfwGetPrimaryMonitor(), &widthmm, &heightmm);
			const float defaultDPI = 96.0f;
			sibr::Vector2i dsize = desktopSize();
			_scaling = sibr::clamp(std::round(dsize.x() / (widthmm / 25.4f) / defaultDPI), 1.0f, 2.0f);
			if (_useGUI && args.hdpi) {
				ImGui::GetStyle().ScaleAllSizes(scaling());
				ImGui::GetIO().FontGlobalScale = scaling();
			}
		}
	}

	Vector2i		Window::desktopSize( void )
	{
		const GLFWvidmode * mode = glfwGetVideoMode(glfwGetPrimaryMonitor());
		return Vector2i(mode->width, mode->height);
	}

	Vector2i		Window::size( void ) const
	{
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			return _size;
		}
#endif
		Vector2i s;
		glfwGetWindowSize(_glfwWin.get(), &s[0], &s[1]);
		return s;
	}

	void Window::position(const unsigned int x, const unsigned int y)
	{
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			_position = Vector2i(x, y);
			return;
		}
#endif
		glfwSetWindowPos(_glfwWin.get(), x, y);
	}

	Vector2i Window::position() const {
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			return _position;
		}
#endif
		Vector2i s;
		glfwGetWindowPos(_glfwWin.get(), &s[0], &s[1]);
		return s;
	}

	bool			Window::isOpened( void ) const
	{
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			return !_shouldClose;
		}
#endif
		return (!_shouldClose && !glfwWindowShouldClose(_glfwWin.get()));
	}

	void			Window::close( void )
	{
		_shouldClose = true;
		if (_glfwWin) {
			glfwSetWindowShouldClose(_glfwWin.get(), GL_TRUE);
		}
	}

	bool Window::isFullscreen(void) const
	{
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			return false;
		}
#endif
		return glfwGetWindowMonitor(_glfwWin.get()) != NULL;
	}

	void Window::setFullscreen(const bool fullscreen) {
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			(void)fullscreen;
			return;
		}
#endif
		const bool currentState = isFullscreen();
		if((fullscreen && currentState) || (!fullscreen && !currentState)) {
			return;
		}
		if (fullscreen) {
			_oldPosition = position();
			_oldSize = size();
			GLFWmonitor* monitor = glfwGetPrimaryMonitor();
			const GLFWvidmode* mode = glfwGetVideoMode(monitor);
			glfwSetWindowMonitor(_glfwWin.get(), monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
			glfwSwapInterval(_useVSync ? 1 : 0);
		} else {
			glfwSetWindowMonitor(_glfwWin.get(), NULL, _oldPosition[0], _oldPosition[1], _oldSize[0], _oldSize[1], 0);
		}
	}

	void			Window::size( int w, int h )
	{
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			_size = Vector2i(w, h);
			viewport(Viewport(0.f, 0.f, static_cast<float>(w), static_cast<float>(h)));
			return;
		}
#endif
		glfwSetWindowSize(_glfwWin.get(), w, h);
		Vector2i s = size();

		if (s[0] != w || s[1] != h)
			SIBR_WRG << "Attempting to resize the window to an unsuported resolution "
			"(w = " << w << ", h = " << h << " ), using w = " << s[0] << ", h = " << s[1] << " instead." << std::endl;

		viewport(Viewport(0.f, 0.f, (float)(s[0]), (float)(s[1])));
	}

	void Window::setFrameRate(int fps)
	{
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			(void)fps;
			return;
		}
#endif
		if (fps == 60) {
			glfwSwapInterval(1);
		} else if (fps == 30) {
			glfwSwapInterval(2);
		} else if (fps == 15) {
			glfwSwapInterval(3);
		}
	}

	bool Window::isVsynced(void) const
	{
		return _useVSync;
	}

	bool Window::isGUIEnabled(void) const
	{
		return _useGUI;
	}

	void Window::setVsynced(const bool vsync) {
		_useVSync = vsync;
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			return;
		}
#endif
		glfwSwapInterval(_useVSync ? 1 : 0);
	}

	void				Window::enableCursor( bool enable )
	{
#ifdef GLEW_EGL
		if (_usesHeadlessEGL) {
			(void)enable;
			return;
		}
#endif
		glfwSetInputMode(_glfwWin.get(), GLFW_CURSOR, enable? GLFW_CURSOR_NORMAL : GLFW_CURSOR_HIDDEN);
	}

	GLFWwindow * Window::GLFW(void) {
		return _glfwWin.get();
	}



} // namespace sibr
