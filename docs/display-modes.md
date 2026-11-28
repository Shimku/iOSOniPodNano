# App display modes on the iPod nano screen

The iPod nano screen is 240x432 points, smaller and narrower than the 320x480
iPhone screen most apps were built for. `libn31ui.dylib` picks one of these
modes for every app:

| Mode | Info.plist value | What it does |
|---|---|---|
| Sharper Text | `native` | UIKit lays the app out at 240x432. Best for apps that use standard controls and autoresizing. |
| More Compatible | `compatible` | 240 points wide, 480 points tall scaled to 432. |
| Scale to Fill | `fill` | 320x480 at 0.9x. Fills the height, crops 24 px at each side. Default for third-party apps. |
| Scale to Fit | `fit` | 320x480 at 0.75x. Shows the whole app with black bars, nothing cropped. |
| Stretch to Fill | `stretch` | 320x480 scaled to 240x432 without keeping the aspect ratio. |

Built-in Apple apps and `com.n31.*` apps use Sharper Text. Any other app can opt
in to a mode from its own `Info.plist`:

```xml
<key>N31DisplayMode</key>
<string>native</string>
```

The user's choice in Settings > Zoom always wins over the app's choice. Landscape
games that should never be cropped can use `fit`.
