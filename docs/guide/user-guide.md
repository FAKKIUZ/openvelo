# OpenVelo user guide

Short tour of what OpenVelo does on the GEOID CC700 Pro.

**How far to trust this page.** Items marked *(not yet tried on the device)* are in the code and pass the project's tests and the PC simulator, but nobody has used them on a real CC700 Pro yet. Sensors, battery life, Wi-Fi stability and speed on the device are not measured. The interface defaults to Italian; English, Spanish, French, German, Czech and Russian are available (Settings > Language and region); Spanish, French, German, Czech, Russian and parts of English still need review. This guide uses the English names.

## Keys and touch

The device has three buttons: **Left** and **Right** on the lower edge, **Power** on the upper edge. A click does one thing during a ride, one on Home and one on the other pages (settings, routes, history and so on); each can be changed in Settings > Buttons. The defaults:

| Button | Click during a ride | Click on Home | Click on other pages | Hold |
|---|---|---|---|---|
| Left | next page | nothing | back | |
| Right | pause | start | start | end the ride |
| Power | manual lap | screen off | screen off | power off or restart |

The choices are: during a ride *Next page*, *Pause*, *Lap*; on Home *Start ride*, *Screen off*, *Control centre*; on the other pages *Back*, *Go to Home*, *Start ride*, *Screen off*; *No action* everywhere. The holds cannot be changed. Both ask first, and the question appears while you are still holding the button. With the screen off, the first touch or click only lights it again. *Screen off* does nothing while you are riding. On the pause page Right always resumes and the other two do nothing.

These separate choices, the restart and the end-of-ride question during the hold came with version 0.4.0. *(tried indoors on a CC700 Pro, not yet on a real ride)*

On the touch screen swipe sideways for pages and tap an icon to open it. If the device hangs, c606-oss reports that holding all three buttons for a few seconds hard-resets it (not tried by this project).

## Home and activities

The Home screen shows your totals, the current activity, Sensors, Routes, Training, History and Settings.

![Home](images/home.png) An **activity** (road, gravel, MTB, trekking, or your own, up to 8) has its own data pages, its own name written into the ride file and its own bike. Switch activity from the Home activity card.

## Data pages

Settings > Activities > the activity > Data pages. Each activity has its own pages. Pages use a grid of cells, each cell shows one value (speed, distance, time, heart rate, cadence, power, altitude, gradient, climb data and more, with current, average and maximum variants). "--" means that there is no value yet. While you edit a page, a cell without a value shows an example (numbers, graphs, a climb, a small map), so you can see what it will look like; during a ride only real values appear. You can add, move and resize cells, start from a model or copy the pages from another activity ("Copy from..."). In versions after 0.5.1, "Reorder", in the same menu, changes the order of the pages: the arrows move a page up or down, and the numbers follow the position. Tap a "+" to add a cell. From version 0.4.0 the data are in eight groups (ride, training, laps, climb, route, time and weather, bike, device): tap a group, then the value; the group of the value in use is blue. Ride has two times: session time, without the pauses (automatic pauses too, when they are on), and total time, with them; up to 0.3.0 there is only the first. Climb has, from version 0.4.0, also the ascent: the metres climbed since the start of the ride, "--" until the first altitude of the satellites, and for the whole ride when the ride is not being recorded (storage not prepared, for example). Route has, from version 0.4.0, also the time left to the end of the route and the arrival time, in hours and minutes. They use the average speed of the ride so far, without the pauses: they do not know the climbs still ahead, so before a long climb they are too optimistic. They show "--" without a ride or a route, more than 50 m away from the route, after 30 seconds without a satellite position, and until you have ridden both 500 m and 2 minutes; the arrival time also needs the clock. In a pause the time left stays the same and the arrival time moves on. Without a wheel sensor, the distance ridden while the satellites are lost is not counted: the average speed drops and the arrival time is too late, more so on a short ride. Route also has, from version 0.4.0, the route profile: the elevation of the whole route, with a dot where you are, the part already ridden faded, the length and the highest point. The climbs have the colour of their average gradient, the rest is grey; with the climbs switched off in the settings it is all grey. It needs a route with elevations. More than 50 m away from the route it says "Off route", and "Searching GPS..." before the first satellite position. Route also has, from version 0.4.0, the next turn: arrow, distance and, when the map knows it, the name of the street. It looks 400 m ahead at most, so a turn appears between 400 and 200 m before it; until then it says "No turn nearby". It works with the directions switched off too. On a page that has it the turn card does not open, the tone stays. Training has, from version 0.4.0, also two zone bars, one for the heart rate and one for the power: the zone you are in is in full colour, the others are faded, and a mark shows how far you are inside it; the number of the zone is on the left, the live value on the right. They are as wide as the page. Without the sensor the bar is grey; the one of the power also needs your FTP (Settings > Profile). Training also has, from version 0.4.0, the average power of the last 3, 10 and 30 seconds, steadier to read than the live power. The seconds without pedalling count as zero, and a pause does not stop it. A new ride starts it again; in the first seconds it is the average of those so far. It shows "--" without the sensor. From version 0.4.0 there are also three graphs of the last 18 minutes of the ride: heart rate and power in Training, speed in Ride. They are as wide as the page and two or three rows high, with the live value on top. A new column comes every 10 seconds, on the right, and is the average of those seconds; the first one comes 10 seconds after the start. The height fits the values on the screen: the graph shows how they change, it has no numbers on the side. Heart rate and power have the colour of the zone, grey below the first one; without your FTP the power is all grey. A lost sensor leaves a gap. In a pause the graphs stop, and a new ride starts them again. The bar under the page has, from version 0.4.0, four keys: back, undo, models, page on or off. Undo takes back one change at a time, up to the last eight, until you leave the page (several taps in a row on format are one change); up to 0.3.0 the key says "Cancel" and puts the page back as it was when you opened it. A model keeps the data of the page that fit in it and, from version 0.4.0, fills the places left with usual data (speed, distance, time and so on). Tap a cell to change it: from version 0.4.0 it gets a yellow frame and the bar shows its own keys, data, format (each tap gives the next size that fits), move and delete. Move lights the places where the cell can go: free cells, and cells of the same size, which change place with it; the key is dimmed when there is none. Tap the cell again, or press the left key, to let it go; the undo key is back then. Up to 0.3.0 the cell opens a screen of its own with the same choices, and move takes only free cells. The climb page, in the same menu, can also go back to its factory layout.

## Recording

![Data page with a turn card](images/ride-turn-card.png)

Rides are saved as standard **FIT** files in `openvelo/rides/` (Strava, Garmin Connect and similar import them). Auto pause (Settings > Activities, per activity) pauses below a speed you set. The History screen lists your rides; you can send them to your phone. Tap a ride for its details; from version 0.4.0 the elevation chart is under the map.

Tap a ride for its details: the track on the map, then one card per topic (summary, speed, heart rate, cadence, power, elevation, gradient, temperature). Values that were not recorded are not shown. With more than one lap there is also a Laps page (the first 50). "Use route" rides the same track again. A long ride takes a moment to open.

![History](images/history.png)

## Maps and navigation

Maps: see [maps.md](maps.md). The map page shows your position, your track and the loaded route. *(From version 0.4.0; not yet tried on a ride)* With the map turned in the direction of travel, your position is drawn three quarters of the way down, to show more road ahead; with north up it stays in the middle. Tap the compass to switch between the two.

| Day | Night |
|:--:|:--:|
| ![Map, day](images/ride-map-day.png) | ![Map, night](images/ride-map-night.png) |

- **Zoom**: `+` and `-` step through five scales (500, 200, 100, 50 and 20 m on the scale bar). Near a turn the map goes to 50 m by itself if it is further out, then back. The 20 m scale is for a close look and only chosen by hand; turns do not change it. With **Auto zoom** on, the map returns to 100 m about a minute after you last changed the scale; with it off, the scale stays as you set it. The further out, the thinner the lines: small streets become thin grey lines and the main roads stand out. If the symbols of the useful places cover the streets in a town centre, hide them from the pause menu.
- **Routes**: load a `.gpx` (or a past ride) in Route. Put files in `openvelo/routes/`, or use "Get from phone". Tap a route for its details: map, distance, climb and elevation, and a switch to ride it backwards. From version 0.4.0 the list opened from an activity (Home > the activity > Route) shows the same page first: "Use route" at the bottom chooses the route and goes back to the activity *(tried indoors on a CC700 Pro)*. A file that cannot be read says "Route unreadable" there and has no button. From version 0.4.0 the elevation chart of the route is under the map, when the file has elevations; the switch turns it round too. From version 0.5.0 the chart also shows the highest and lowest elevation and the distances, and the climbs have the colour of their gradient, the same as on the climb page: green, yellow, orange, red, purple from the easiest to the steepest; level and downhill are grey, and very short climbs may not stand out. *(seen indoors on a CC700 Pro)* The chart of a ride is the same. The map there shows main roads, water and place names, without woods and meadows. Waypoints in the GPX are shown. Routes saved by the original GEOID firmware are in the same list, newest first: they can be ridden but not deleted, and they have no waypoints. The list shows the 32 newest. From version 0.3.0 "Get from phone" is also there during a ride (pause > route), and on the phone page you can choose several files together. During a ride a route sent alone opens its page and is used only after "Apply"; several routes only join the list. Out of a ride, a route sent alone is used at once. Maps cannot be sent during a ride.
- **Turn guidance** (Settings > Map > Directions ("Indicazioni" in Italian)): off, arrow only, or arrow with street name. The card shows the next turn when it is within 200 m. From version 0.4.0, when a second turn follows within 100 m, the card also shows it: a smaller arrow on the right, with the distance between the two turns under it (for example "+40 m"). A page with the next turn cell shows only the first one. A turn that is already within 200 m when you pass the one before it now has its own tone and card at once; within 100 m there is one tone, and the card stays until the turn. Also from version 0.4.0, if you ride the route the other way, after about 10 seconds there are no turn cards, tones or map zoom for turns, and the next turn cell says "Wrong way". A strip says "Wrong way on the route", with one tone; a tap closes it. The climb page does not open by itself (one opened by itself closes), the climb values show "--" and the climb profile says "Wrong way". All this comes back once you ride the right way again. The distance and time left still count along the route as it was made. In versions after 0.5.1, on a part ridden long before, or off the route close to a part much further on, they are counted from where you last followed the route. On very tight hairpins this may not be noticed. To follow a route from its end, use the switch that rides it backwards. *(tried only on a computer)* From version 0.5.0 a roundabout is one turn: the distance is to its entry, the arrow goes from the way in to the way out, and the name is that of the road you leave on. The card stays until you are out, also when you go straight on. It is found from the shape of the roads on the map; when it is not recognised, you get the usual turn cards. There are also fewer "straight on" cards where the road does not really change. *(tried only on a computer)*
- **Route colours** *(from version 0.4.0; not yet tried on a ride)*: in a ride the part of the route behind you is grey, the part still to ride is blue. A road you have ridden and will ride again later is light blue (dark blue at night), full blue when you are back on it, and grey after the last time. Close up, a way out and a way back drawn side by side in the GPX are two lines, one grey and one blue. A part you skipped is grey too. In versions after 0.5.1, after a long detour the part already ridden is not counted again: if you ride it the other way you are told "Wrong way", and the end of the route is still ahead. More than 50 m away from the route the colours stay as they were.
- **Rejoin** (Settings > Map > Rejoin): when you leave the route by more than 50 m for 5 s, OpenVelo computes a way back on the roads and shows a yellow card. This needs a `.ovroads` file for the area. It does not route to a destination: it only brings you back to the route. In versions after 0.5.1, when the way back starts behind you the card says "Turn around", with a U-turn arrow; far from the next turn, on a road without a name, it says "Follow the yellow line". *(not yet tried on the device: beep, how long the card stays after rejoining)*
- **Arrival**: a popup "You have arrived" appears near the end of a long route; from version 0.4.0 also at the end of every further lap in the same ride. In versions after 0.5.1 it appears only within 50 m of the route. *(not yet tried on the device)*
- **Closing alerts with a tap**: touch a turn card, the yellow rejoin card, a warning strip (GPS lost, sensor lost, off track, wrong way, lap, goal), the town sign or the "Map not available" box to close it. A closed turn card stays hidden for that turn and comes back 50 m before it, with the beep; closed when you are already close, it does not come back. The other alerts come back when their cause ends and happens again. Pop-ups with buttons and short messages are not affected. *(not yet tried on the device)*

## Climbs

![Climb page](images/climb.png)

OpenVelo finds climbs on the loaded route and shows profile, gradient and remaining ascent as you ride (a ClimbPro-style page). Current thresholds are provisional (PC: 500 m and 3 %; device: 400 m and 2.5 %). You can add a climb page to your data pages (Settings > Climbs). *(field test pending)* From version 0.4.0, while you ride the route the other way the climbs are hidden, see [Turn guidance](#maps-and-navigation). The climb page opens by itself for a climb and goes back to the page you were on when the climb is over. From version 0.4.0 it does so after a pause too, and when you are more than 50 m away from the route it stays open for 30 seconds, with "--" for the values, before it goes back. *(tried only on a computer)*

## Reminders to drink and to eat

In versions after 0.5.1, Settings > Reminders has two times, "Drink" and "Eat": off, or from 5 to 120 minutes in steps of 5. Both are off until you set them, and they are the same for all activities. During a ride a window with a bottle, a cookie or both opens in the middle of the screen, with two tones (unless the alert sounds are off). It closes by itself after 8 seconds, or with a tap; the keys keep working while it is open. Only the time you ride counts, not the pauses. The reminder waits while a turn is within 200 m, while you are being led back to the route, or while a menu or another window is open. After a minute of waiting only a turn within 50 m, a menu or another window still holds it. If a menu, another window or a turn comes while the reminder is open, it closes and does not come back until its next time. Changing one of the two times during a ride starts its count again from zero; the other goes on. *(tried on a CC700 Pro; the wait near a turn and on the way back to the route only on a computer)*

## Sensors

Settings > Sensors. ANT+ heart rate, speed, cadence and power sensors. Power calibration is in the sensor detail. *(not verified on the device: power calibration, searching for sensors)* Strava is not available yet.

## Phone and Wi-Fi

Wi-Fi networks are saved in Settings > Connections > Wi-Fi networks ("Add from phone": the device shows a code, you join its network and fill in the name and password on a web page, so nobody types on the small screen; T9 typing is also available where you write). "Get from phone" and "Rides to phone" (History) use the same temporary network, called `OpenVelo`, with a password shown on the screen. The phone page is in Italian when the device is in Italian, in English with any other language. Wi-Fi uses a lot of the device's memory and has been unstable at times *(known issue)*.

**Automatic updates** *(from version 0.3.0; on the device only the check for a new version has been tried)*: with Wi-Fi on and connected to a saved network, out of a ride, the device updates the time and the GPS data and looks for a new version by itself: the time at every start and then once a day, the GPS data when the saved copy is a day old, the new version once a day. To do this it contacts three services on the Internet without asking: `pool.ntp.org` for the time, `rfs-fitness.rfsvr.net` for the GPS data and GitHub (`github.com` and its file servers) for the new version, the same ones as with "Update the time", "GPS assist" and "Update". It only downloads: your rides, routes and position are not sent, but, as with any connection, the servers see your Internet address. It is on by default; turn it off in Settings > Connections > Automatic updates (the row is there only while Wi-Fi is on). It never installs a new version by itself: when it finds one, a window on Home says so, once for each version, never during a ride ("View" opens the Update page, "Later" closes the window). Until you install it, Settings > System > Update shows its number.

## Status bar icons

*(After version 0.5.1 the icons have this order and the battery number has no percent sign.)* On the left: time, temperature, a red dot while recording (amber when paused) and a padlock when the touch is locked. On the right:

- **Wi-Fi**: no icon = switched off; grey = on, not connected; grey and barred = off for the ride, pauses included (it comes back when the ride ends); dark (white at night) = connected, with one to three arcs for the signal. Up to version 0.2.0 Wi-Fi connects only while a function needs it (maps, update, time, GPS help), so the icon is grey most of the time. From version 0.3.0, with the switch on and out of a ride, the device joins a saved network nearby by itself (not a hidden one) and stays connected; it turns Wi-Fi off when the ride starts and joins again when the ride ends. What this costs in battery is not measured yet. With "Get from phone" it lights up when the phone joins the device's network.
- **Bluetooth**: no icon = switched off; grey = on, no phone connected; dark (white at night) = phone connected.
- **Sensors**: the number of sensors connected now; the icon is grey when there are none (after version 0.5.1).
- **GPS**: green = position found; amber = searching; grey = no signal from the GPS receiver.
- **Battery**: the number is the charge in percent; a bolt = charging.

Settings > Display > Status bar hides the temperature, GPS, sensors or the battery percentage.

## Control centre and pause menu

- **Control centre**: tiles for lock, theme (day/night), sound mute (grey when all sounds are off) and power off or restart.
- **Pause menu**: route, sensors, lock, and a tile to hide or show points of interest on the map *(not yet tried on the device)*.

## Settings

![Settings](images/settings.png)

Profile and Zones (calories, heart rate and power zones), Activities, Bikes, Map, Climbs, Reminders (after 0.5.1, see [Reminders to drink and to eat](#reminders-to-drink-and-to-eat)), Display (brightness, auto brightness, sleep), Sounds, Language and region (units, time format, time zone, summer time), Connections (Wi-Fi, networks, Automatic updates, Bluetooth, Phone, Notifications), Buttons, System. System has USB drive, About, Update, Diagnostics, Technical log (a new file in `openvelo/logs/` at every start; the device keeps the last 10 and deletes the oldest by itself, so copy to the PC the ones you want to keep) and Reset settings, which does not delete rides or routes. From version 0.3.0 "Update the time" is in Language and region and "GPS assist" (finds the satellites faster) in System, no longer in the page of each saved network: the device picks the network by itself, the one it is connected to or else the strongest saved one nearby *(not yet tried on the device)*.

## Phone notifications (Bluetooth)

Bluetooth is off by default. Settings > Connections > Bluetooth turns it on.

- **iPhone**: no app needed. Pair in the iPhone's Settings > Bluetooth (the device is called "OpenVelo") and allow it to share system notifications.
- **Android**: install the companion app OpenVelo Notify (`openvelo-notify-<version>.apk` on the [Releases page](https://github.com/FAKKIUZ/openvelo/releases)) and choose the apps to forward. Read [its instructions](../../android/README.md) first: Play Protect blocks the install.

The phone and the device show the same 6-digit code when they pair. A device that cannot show the code is refused and does not replace your phone *(not yet tried on the device)*. The device remembers one phone at a time: a new one takes the place of the last.

**Settings > Connections > Phone** shows the phone: Connected, Paired (known, but not connected now) or None. The row is there only while Bluetooth is on. "Not available" means that the device could not read the stored phone: restart it.

To remove the phone:

1. Tap **Forget phone** and confirm. If the phone is out of range this can take some seconds.
2. Remove "OpenVelo" on the phone too, in its Bluetooth settings (on iPhone: Forget This Device). The device cannot do this. Until you do, the phone does not connect again (on iPhone, even if you tap OpenVelo in its list).

Only notifications stop: rides, sensors, maps and routes do not use this link. To use the phone again, pair it as the first time. If the device says "Failed, try again", the phone is still paired. Settings do not open during a ride, so do this before or after it. *(tried on the device with one iPhone and one Android phone)*

A notification shows as a band at the bottom of the screen for 6 seconds; tap it to close it. The band shows the app name, the title and up to two lines of text; with an iPhone, from version 0.3.0, the app name is the one the iPhone gives, in the language of the phone; a call has a green frame. Settings > Connections > Notifications chooses: show, sound, title only. Messages are never saved: the text stays in memory only while it is shown. The pairing key is kept in `openvelo/ble/` on the device, so the phone reconnects after a restart. *(tested with one iPhone and, for pairing and the test notification only, one Android phone; not tested during a ride, and battery use is not measured.)* After the first time Bluetooth is turned on, it keeps about 39 KB of memory until the next restart, even when switched off.

## Updates

Settings > System > Update > Check for updates. See [install.md](install.md). OpenVelo installs only when you ask, and checks the signature before writing anything. Up to version 0.2.0 it also looks for a new version only when you ask; from 0.3.0 see "Automatic updates" above.

## Storage

**Prepare it once, after installing.** Until then nothing is kept: rides are not recorded to a file, and the language, the settings and the Wi-Fi networks are lost at the next restart.

- **From version 0.3.0** the first start asks for it, right after the language: tap **Prepare**. If it fails you can tap **Go on without saving** and prepare it later in Settings > System > **Prepare the storage**. What you set before preparing is kept. Wi-Fi networks and new bikes cannot be added, and the climb page cannot be changed, until then. No restart is needed. *(preparing at the first start was tried on one device; the case where it fails was not)*
- **Up to version 0.2.0:** Settings > System > **Prepara la memoria** (in Italian in every language), confirm, then restart. Settings changed before may be lost. *(not yet tried on the device)*

The row in System disappears once the storage is prepared.

If the device says "An openvelo folder already exists", or from version 0.3.0 if the first start does not ask and the message "Storage not ready" appears, there may be an `openvelo` folder without a valid `LAYOUT` file: it was created from a computer, or that file is missing or damaged. OpenVelo does not use or change the folder. **Do not delete it: it may hold your rides.** Rename it over USB (Settings > System > USB drive), eject the disk, restart, prepare the storage, then copy your files into the new folder, all except the old `LAYOUT`. *(not yet tried on the device)*

OpenVelo writes only inside `openvelo/` on the eMMC. It never formats or deletes anything outside it. Eject the USB disk from your computer before unplugging the cable.

## Known limits

- Wi-Fi can be unstable; internal RAM is the bottleneck.
- Some translations are unreviewed (English, Spanish, French, German, Czech, Russian).
- The sensors list is simple; two sensors of the same kind may mix up *(known)*.
- Rejoin cannot cross from one map region to another.
- After a USB reset the screen stays black until you press a key. If the unit does not start at all, see "The unit does not start" in [restore.md](restore.md).

*All pictures are simulator screenshots with made-up data (see [images/README.md](images/README.md)).*

## Going back

[restore.md](restore.md) puts the original software back.

**An older OpenVelo version can reset your settings.** It does not read settings saved by a newer version with a different settings format: it starts from the factory values (language, brightness, climbs and so on) and **saves them by itself a few seconds after the first start**, over yours. Sensors paired with the original software come back; those added only in OpenVelo are lost. Version 0.2.0 and earlier do this with the settings of 0.3.0, version 0.3.0 does it with those of any later version, because the buttons have new settings, and versions 0.4.0 to 0.5.1 do it with those of any version after 0.5.1, because of the reminders to drink and to eat. In 0.3.0 and earlier, the data pages of an activity also go back to the factory ones when they use a cell added in 0.4.0 ("Total Time", "Ascent", "Time Left", "Arrival", "Route profile", "HR zone bar", "Power zone bar", "Next turn", "Power 3 s", "Power 10 s", "Power 30 s", "HR graph", "Power graph", "Speed graph"): change those cells before you go back. Rides, routes and maps are not touched. *(from the code, not yet tried on the device)*

- **Before you install the older version**, copy the `openvelo/config/` folder to your computer (Settings > System > USB drive) and eject the disk. After the first start it is too late. Keep the copy private and do not attach it to a bug report or a forum post: it holds your Wi-Fi passwords in plain text.
- **When you are back on the newer version**, copy the saved files into `openvelo/config/` the same way, replacing those on the device, eject the disk and restart. Changes made in the meantime are lost.
