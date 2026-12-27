# Rumble the Dragon

**Built for the AXIS D6310 Air Quality Sensor.**

A game that helps children keep the noise down. Rumble the dragon is asleep in the sensor. Get too loud and he stirs, wakes up, and asks for softer voices. Go quiet again and you earn a rainbow.

<img src="docs/img/asleep.png" alt="The app's page: Rumble is fast asleep, above a graph of the last hour's noise" width="560">

> This is an independent project. It is not made, endorsed or supported by Axis Communications AB.

## How the game works

| What happens | What Rumble does |
| --- | --- |
| Noise passes 70, 78 or 86 dB | The light changes at once, a stronger color for each level |
| It stays that loud for 15 seconds | He speaks: stirring, waking up, or wide awake |
| Below 66 dB for 30 seconds after a warning | A rainbow and a thank you |
| 25 minutes of calm play | A surprise rainbow. An empty room earns nothing |

- He has 24 lines, picked at random, and uses every line in a group before repeating one.
- He ignores his own voice, and does not nag when noise simply continues: one reminder every 3 minutes at most.
- He plays from 07:00 to 20:00. The levels, times and volume are all settings.
- A light the device already shows, such as an air quality color, comes back when the game's light ends.

## What you need

- An **AXIS D6310 Air Quality Sensor** with AXIS OS 12.10 or later. It is tested with AXIS OS 13.0.

The game uses the sensor's microphone, speaker, light and motion sensor. Other 64-bit (`aarch64`) Axis devices with a microphone, speaker and signaling light might run it, but none have been tried.

## Install

1. Install the `.eap` file under **Apps** in the device's web page, and start it.
2. Open the app. If the device needs setting up, two buttons show at the top:
   - **Noise readings: Turn on** turns on Sound pressure level in the device's audio analytics, with a reading every 5 seconds.
   - **Dragon lights: Add** adds 8 light profiles whose names start with "Dragon".

   <img src="docs/img/setup.png" alt="The two setup buttons" width="480">

3. Start with the volume low and raise it until it suits the room.
4. Try the noise levels for a day. If he speaks too often, raise them. If all three levels go off together, move them further apart: 8 dB or more between them works well.

The app never changes the device's settings by itself, only when you press one of those buttons. Removing the app leaves both changes in place.

## Showrooms and shared spaces

These are all off by default.

**Demo mode** shows the whole game in about a minute: he speaks after 4 seconds of noise, and 8 quiet seconds win a rainbow. Your own times return when you turn it off.

**Quicker reactions** has the device send its sound level every second instead of every 5, so the light and the live page follow the room closely. It changes the device's Sound pressure level setting, and only when you press the button. The same button changes it back.

Turn on **Play only when someone moved recently** and Rumble stays quiet and dark until the device's motion sensor sees someone, so background noise in an empty room does not set him off. He keeps playing for 5 minutes after the last movement, or as long as you choose, because motion sensors can miss people who stand still.

<img src="docs/img/showroom.png" alt="The showroom option" width="480">

## The live page

**Live page**, on the settings page, opens a full-screen Rumble for a TV or tablet. He opens his eyes, talks and wins his rainbow along with the real one in the device. Beside him it shows what the device hears, what the game decides and what it does, updated as it happens. **Hide details** leaves just the dragon. In full screen, the page keeps the screen from going to sleep.

<img src="docs/img/live.png" alt="The live page: Rumble is awake and breathing fire at 88 dB, with the technical details beside him" width="640">

The page is at `/local/dragon_game/live`. A device account with viewer rights is enough to show it, so a public screen does not need an administrator signed in. It makes no sound itself: Rumble speaks from the device.

## Pause and Home Assistant

**Pause for music or TV** is silent and ends by itself after 3 hours.

With an MQTT broker entered on the settings page, the game appears in Home Assistant by itself: switches for the game and the pause, and sensors for Rumble's mood, the noise level and today's stars. The topics are under `dragon_game/<serial number>/`.

## Privacy

The app reads noise levels in dB from the device. It does not record, store or send any sound, and it needs no internet connection.

## Build and test

Building needs Docker or Podman:

```sh
./build.sh
```

The tests of the game's rules need only a C compiler:

```sh
tests/run.sh
```

`tests/app.sh` runs the whole app on your computer with a pretend device, and serves the settings page at <http://localhost:8099/index.html>. Run `./build.sh` first.

## Website

The site in `docs` is plain HTML. To publish it with GitHub Pages, choose **Deploy from a branch**, `main` and `/docs` in the repository settings.

## License

The code is under the [BSD 3-Clause License](LICENSE). The **audio clips** in `app/clips`, `app/html/clips` and `docs/audio` are not. They were made with ElevenLabs, whose terms apply to them:

- **Do not assume commercial use is allowed.** It depends on the ElevenLabs plan the clips were made on, and no commercial license for them is given here. For commercial use, replace them with your own.
- **Do not pass the clips on as separate audio files** or as part of a sound library.

Details are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). To replace the clips, keep the file names in `app/clips` and `app/html/clips`, put your lines in `app/settings/clips.json`, and build again.
