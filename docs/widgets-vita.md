# Home Vita 0.6.0

Medium Home puts system folders, games and widgets in the same eight-column grid.
Hold a widget on the touchscreen for about half a second and drag it to its
new position. Neighboring icons automatically fill the remaining cells.
Widgets stay in place as you swipe between groups of icons. For a crowded
layout the launcher can reduce a widget to a single cell.

**Square** opens the widget tray on Home. **Select** switches among its three
sets of controls. Tap Add or Remove, or use Triangle. Confirm opens the
highlighted widget. L/R changes the automatic order. The bell at the top
opens launcher alerts. The house in the dock returns from a folder.

## Pin a photo

1. Copy PNG or JPEG files to `ux0:data/Home/widgets/` or take a Vita screenshot.
   The picker also offers up to 24 files from `ux0:picture/SCREENSHOT/`.
2. Highlight **Image** on page two and press **Square**. For a second
   independent photo, highlight **Gallery** and press **Square**.
3. Choose a thumbnail. **L/R** cycles wide, square and tall. **Square** toggles
   fit and fill. In fill mode the D-pad moves the crop between nine anchors.
4. Confirm to pin. Leave the file in place. The saved layout references its path.
5. Open a pinned photo for a full-screen view. **Square** changes the image.
   **Triangle** unpins the image or restores Gallery rotation. The file stays intact.

## Launching and alerts

With **Game Tile Press Action** set to **Show Info First**, confirm a game
to open its artwork and press confirm again to play. Square opens further
details. Tap the lower labels to view media, achievements or activity.
A clear logo appears when available from the scraper.

The top-left bell keeps the latest seven launcher messages during this run. Up to four recent apps appear beside the bell. Triangle
clears the list. It does not read the Vita system inbox.

## Music, Battery and Shuffle

Press Select twice in the widget tray to reach page three. Music streams a
single local file at `ux0:data/Home/music.wav` (48 kHz stereo, signed 16-bit
PCM WAV). Tap to play, pause or resume. Playback ends with the track or when
the launcher closes. Battery opens quick settings. Shuffle opens a random
game for review before launching it.

Home displays used and total ux0: storage to the left of Wi-Fi in decimal GB, refreshed every 15 seconds.

## Implementation

Native Vita UI based on the iiSU Alpha 7.5 package's widget options, artwork
and detail resources. The [public repository](https://github.com/iisu-network/iiSU)
at 2fc0279 contains promotional material and release metadata. The Vita build
does not host Android widgets, HTML widgets or RetroAchievements accounts.
