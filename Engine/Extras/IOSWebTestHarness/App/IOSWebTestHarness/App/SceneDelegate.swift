import UIKit

final class SceneDelegate: UIResponder, UIWindowSceneDelegate {
    var window: UIWindow?

    func scene(_ scene: UIScene, willConnectTo session: UISceneSession, options connectionOptions: UIScene.ConnectionOptions) {
        guard let windowScene = scene as? UIWindowScene else { return }
        let window = UIWindow(windowScene: windowScene)
        let vc = RootViewController()
        window.rootViewController = vc
        window.makeKeyAndVisible()
        self.window = window
        Harness.shared.sceneReady(vc)
    }

    func sceneDidBecomeActive(_ scene: UIScene) {
        Harness.keepAwake()
        Harness.configureAudio()
        emit("app.state", ["state": "active"])
    }

    func sceneWillResignActive(_ scene: UIScene) {
        emit("app.state", ["state": "inactive"])
    }

    func sceneWillEnterForeground(_ scene: UIScene) {
        Harness.keepAwake()
    }

    func sceneDidEnterBackground(_ scene: UIScene) {
        emit("app.state", ["state": "background"])
        EventLog.shared.flushSync()
    }
}
