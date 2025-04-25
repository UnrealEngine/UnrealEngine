import SwiftUI
import MetalKit

#if os(visionOS)
import CompositorServices

struct SwiftUIView: View {
	var onClick: () -> Void = {}

	@Environment(\.openImmersiveSpace) var openImmersiveSpace
	@Environment(\.dismissWindow) private var dismissWindow

	@State private var buttonDisabled = false
	@State private var timerCounter = 3
	@State private var timerText = "3"
	let timer = Timer.publish(every: 1, on: .main, in: .common).autoconnect()
	
	func Open()
	{
		print("SwiftUIView Open()")

		buttonDisabled = true
		timer.upstream.connect().cancel()

		Task
		{
			await openImmersiveSpace(id: "ImmersiveSpace")
			
			dismissWindow(id: "SwiftUIView")
		}
	}
	
	var body: some View {
		VStack(spacing: 8) {
			Text("Unreal SwiftMain Splash Screen!")
				.font(.title)
				.bold()
			Button(action: {
				Open()
			}
				   , label: {
				Text("Go Immersive!")
			})
			.disabled(buttonDisabled)
			Text("Automatically go in \(timerText)")
				.id("Countdown")
		}
		.onReceive(timer) { t2 in
			timerCounter -= 1	
			timerText = "\(timerCounter)"
			if timerCounter == 0 {
				Open()
			}
		}
	}
}

struct UEContentConfiguration: CompositorLayerConfiguration {
	func makeConfiguration(
		capabilities: LayerRenderer.Capabilities,
		configuration: inout LayerRenderer.Configuration
	)
	{
		/*
		//let supportsFoveation = capabilites.supportsFoveation
		//let supportedLayouts = supportedLayouts(options: supportsFoveation ? [.foveationEnabled] : [])
		let supportedColorFormats = capabilities.supportedColorFormats
		let supportedDepthFormats = capabilities.supportedDepthFormats
		print("Supported Color Formats: ")
		supportedColorFormats.forEach { colorFormat in
			print(colorFormat.rawValue)
		}
		print("Supported Depth Formats: ")
		supportedDepthFormats.forEach { depthFormat in
			print(depthFormat.rawValue)
		}
		*/
		
		configuration.layout = .shared
		//configuration.layout = .dedicated // separate texture for each eye.  We may need to switch when we implement foveated rendering.
		configuration.isFoveationEnabled = false
		
		// HDR support // Might want to switch based on project settings.
		//configuration.colorFormat = .rgba16Float
		configuration.colorFormat = .bgra8Unorm_srgb
		
		//configuration.depthFormat = .depth32Float  			//PF_R32_FLOAT   	
		configuration.depthFormat = .depth32Float_stencil8 		//PF_DepthStencil 

		
		configuration.defaultDepthRange = [Float.greatestFiniteMagnitude, 0.1]
	}
}

// unused at the moment, but this is how UE can open a SwiftUI view form the Obj-C side
class HostingViewFactory: NSObject
{
	static var onStartImmersive: (LayerRenderer) -> Void = { layer in }

	@objc static func MakeSwiftUIView(OnClick: @escaping (() -> Void)) -> UIViewController
	{
	  return UIHostingController(rootView: SwiftUIView(onClick: OnClick))
	}
}

#if UE_USE_SWIFT_UI_MAIN

@main
struct UESwiftApp: App {
	
#if UE_SDK_VERSION_1
	// VisionOS 1.x only supports full immersion style in Metal rendering apps.
	@State private var style: ImmersionStyle = .full
#else
	// VisonOS 2+ also supports mixed immersion, which we enable by default.
	//@State private var style: ImmersionStyle = .full
	@State private var style: ImmersionStyle = .mixed
#endif
	
	@UIApplicationDelegateAdaptor(IOSAppDelegate.self) var delegate
	
	var body: some Scene
	{
		WindowGroup(id: "SwiftUIView")
		{
			SwiftUIView()
		}

		ImmersiveSpace(id: "ImmersiveSpace")
		{
			// this will make a CompositorLayer that can pull a Metal drawable out for UE to render to
			CompositorLayer(configuration: UEContentConfiguration())
			{
				// on button click, tell Unreal the layer is ready and can continue
				layerRenderer in
					KickoffWithCompositingLayer(layerRenderer)
			}
		}

#if UE_SDK_VERSION_1
		//.upperLimbVisibility(.hidden)
		.upperLimbVisibility(.visible)
#else
		//.upperLimbVisibility(.hidden)
		//.upperLimbVisibility(.visible)
		.upperLimbVisibility(.automatic) // Depth occlusion based hand fading, VisionOS 2+ only
#endif
		.immersionStyle(selection: $style, in: .mixed, .full)
	}
}

#endif

#else

#if os(iOS) || os(tvOS)
struct UEView: UIViewRepresentable {

	func makeUIView(context: Context) -> FIOSView {
		FIOSView()
	}
	func updateUIView(_ uiView: FIOSView, context: Context) {
//		uiView.attributedText = text
	}
}
#endif

struct SwiftUIView: View {
	var onClick: () -> Void = {}

	@State private var buttonDisabled = false

	func Open()
	{
//		print("Layer: \(self.layer)");
		Task
		{
			buttonDisabled = true
			KickoffEngine();
		}
	}
	
//	let timer = Timer.publish(every: 3, on: .main, in: .common).autoconnect()
	
	var body: some View {
		//		print("body view \(self)");
		//		MTKView(frame: self.frame, device: MTLDevice.preferredDevice)
		ZStack() {
#if os(iOS) || os(tvOS)
			UEView()
#endif
			VStack(spacing: 8) {
				Text("SwiftUI in Unreal!")
					.font(.title)
					.bold()
				Button(action: {
					Open()
				}
					   , label: {
					Text("Test Button")
				})
				.disabled(buttonDisabled)
				
			}
			.opacity(buttonDisabled ? 0.0 : 1.0)
			//	.onReceive(timer) { t2 in
			//		print("timer!")
			//		timer.upstream.connect().cancel()
			//		Open()
			//	}
		}
	}
}

#if UE_USE_SWIFT_UI_MAIN

@main
struct BridgeTestApp: App {
	
#if os(macOS)
	@NSApplicationDelegateAdaptor(UEAppDelegate.self) var delegate
#else
	@UIApplicationDelegateAdaptor(IOSAppDelegate.self) var delegate
#endif
	
	var body: some Scene {
		WindowGroup {
			SwiftUIView()
		}
	}
}

//#Preview {
//    SwiftUIView()
//}

#endif

#endif





