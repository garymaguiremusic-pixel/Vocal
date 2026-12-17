"""Builds docs/Vocal-Manual.pdf (the user manual) with ReportLab.

    python3 docs/manual/make_manual.py

Screenshots in docs/manual/images come from the EditorSnapshot tool:
    EditorSnapshot gain.png 1200 720
    EditorSnapshot spectral.png 1200 720 spectral
    EditorSnapshot realtime.png 1200 720 realtime
    EditorSnapshot delta.png 1200 720 realtime delta
"""

from pathlib import Path

from reportlab.lib import colors
from reportlab.lib.enums import TA_CENTER
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.units import mm
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.platypus import (Image, KeepTogether, PageBreak, Paragraph, SimpleDocTemplate,
                                Spacer, Table, TableStyle)
from reportlab.platypus.tableofcontents import TableOfContents

HERE = Path(__file__).resolve().parent
IMAGES = HERE / "images"
OUT = HERE.parent / "Vocal-Manual.pdf"
VERSION = "0.1.0"

FONT_DIR = Path("/usr/share/fonts/truetype/dejavu")
pdfmetrics.registerFont(TTFont("Sans", str(FONT_DIR / "DejaVuSans.ttf")))
pdfmetrics.registerFont(TTFont("Sans-Bold", str(FONT_DIR / "DejaVuSans-Bold.ttf")))
pdfmetrics.registerFont(TTFont("Sans-Oblique", str(FONT_DIR / "DejaVuSans.ttf")))   # no oblique installed; italics are not used
pdfmetrics.registerFontFamily("Sans", normal="Sans", bold="Sans-Bold", italic="Sans-Oblique", boldItalic="Sans-Bold")

INK = colors.HexColor("#1c2026")
ACCENT = colors.HexColor("#2a9aa6")
WARN = colors.HexColor("#d9963f")
MUTED = colors.HexColor("#5d6672")
RULE = colors.HexColor("#d5dade")
SHADE = colors.HexColor("#f1f4f6")

body = ParagraphStyle("body", fontName="Sans", fontSize=9.5, leading=14, textColor=INK, spaceAfter=6)
small = ParagraphStyle("small", parent=body, fontSize=8.5, leading=12, textColor=MUTED)
caption = ParagraphStyle("caption", parent=small, alignment=TA_CENTER, spaceBefore=3, spaceAfter=12)
cell = ParagraphStyle("cell", parent=body, fontSize=8.8, leading=12, spaceAfter=0)
cellb = ParagraphStyle("cellb", parent=cell, fontName="Sans-Bold")
h1 = ParagraphStyle("h1", fontName="Sans-Bold", fontSize=19, leading=24, textColor=INK, spaceBefore=4, spaceAfter=10)
h2 = ParagraphStyle("h2", fontName="Sans-Bold", fontSize=12.5, leading=17, textColor=ACCENT, spaceBefore=12, spaceAfter=5)
bullet = ParagraphStyle("bullet", parent=body, leftIndent=14, bulletIndent=4, spaceAfter=3)
note = ParagraphStyle("note", parent=body, fontSize=9, leading=13, backColor=SHADE, borderPadding=(7, 8, 7, 8),
                      leftIndent=8, rightIndent=8, spaceBefore=6, spaceAfter=12)


class Doc(SimpleDocTemplate):
    def afterFlowable(self, flowable):
        if isinstance(flowable, Paragraph) and flowable.style.name == "h1":
            text = flowable.getPlainText()
            key = "h1-%d" % id(flowable)
            self.canv.bookmarkPage(key)
            self.canv.addOutlineEntry(text, key, level=0)
            self.notify("TOCEntry", (0, text, self.page, key))


def P(text, style=body):
    return Paragraph(text, style)


def bullets(items):
    return [Paragraph(t, bullet, bulletText="•") for t in items]


def table(rows, widths, header=True):
    data = [[P(c, cellb if (header and r == 0) else cell) for c in row] for r, row in enumerate(rows)]
    t = Table(data, colWidths=widths, repeatRows=1 if header else 0)
    style = [
        ("VALIGN", (0, 0), (-1, -1), "TOP"),
        ("LINEBELOW", (0, 0), (-1, -1), 0.4, RULE),
        ("TOPPADDING", (0, 0), (-1, -1), 4),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 4),
        ("LEFTPADDING", (0, 0), (-1, -1), 5),
    ]
    if header:
        style += [("BACKGROUND", (0, 0), (-1, 0), SHADE), ("LINEBELOW", (0, 0), (-1, 0), 0.8, ACCENT)]
    t.setStyle(TableStyle(style))
    return t


def shot(name, text, width=170 * mm):
    img = Image(str(IMAGES / name))
    img.drawHeight = width * img.imageHeight / img.imageWidth
    img.drawWidth = width
    return KeepTogether([img, P(text, caption)])


def cover(canvas, doc):
    w, h = A4
    canvas.saveState()
    canvas.setFillColor(INK)
    canvas.rect(0, 0, w, h, stroke=0, fill=1)
    canvas.setFillColor(ACCENT)
    canvas.rect(0, h * 0.58, w, 3, stroke=0, fill=1)
    canvas.setFillColor(colors.white)
    canvas.setFont("Sans-Bold", 54)
    canvas.drawString(25 * mm, h * 0.64, "Vocal")
    canvas.setFont("Sans", 15)
    canvas.drawString(25 * mm, h * 0.64 - 14 * mm, "Vocal clean-up and leveling")
    canvas.setFillColor(colors.HexColor("#9aa5b1"))
    canvas.setFont("Sans", 11)
    canvas.drawString(25 * mm, h * 0.64 - 22 * mm, "VST3 with ARA 2  ·  Windows 10/11 (64-bit)")
    canvas.setFont("Sans-Bold", 13)
    canvas.setFillColor(colors.white)
    canvas.drawString(25 * mm, h * 0.50, "User Manual")
    canvas.setFont("Sans", 10)
    canvas.setFillColor(colors.HexColor("#9aa5b1"))
    canvas.drawString(25 * mm, h * 0.50 - 7 * mm, "Version " + VERSION)
    img = IMAGES / "gain.png"
    iw = w - 50 * mm
    canvas.drawImage(str(img), 25 * mm, 28 * mm, width=iw, height=iw * 0.6, preserveAspectRatio=True, mask="auto")
    canvas.restoreState()


def page(canvas, doc):
    w, h = A4
    canvas.saveState()
    canvas.setStrokeColor(RULE)
    canvas.setLineWidth(0.5)
    canvas.line(20 * mm, h - 15 * mm, w - 20 * mm, h - 15 * mm)
    canvas.setFont("Sans", 8)
    canvas.setFillColor(MUTED)
    canvas.drawString(20 * mm, h - 12.5 * mm, "Vocal " + VERSION + " – User Manual")
    canvas.drawRightString(w - 20 * mm, 12 * mm, str(doc.page))
    canvas.restoreState()


def build():
    s = []
    s.append(PageBreak())

    # ---- Contents
    s.append(P("Contents", ParagraphStyle("contents", parent=h1)))
    toc = TableOfContents()
    toc.levelStyles = [ParagraphStyle("toc", fontName="Sans", fontSize=10.5, leading=19, textColor=INK)]
    s += [toc, PageBreak()]

    # ---- 1 Introduction
    s.append(P("1. Introduction", h1))
    s.append(P("Vocal cleans up and levels vocal recordings. It removes or turns down breaths, sibilance, "
               "plosive pops, mouth clicks, room reverb and background noise, and rides the level of the voice "
               "so that every phrase sits at the same loudness. Everything it does is non-destructive: the "
               "original recording is never changed."))
    s.append(P("Two ways of working", h2))
    s.append(P("Vocal is a single plug-in that works in two modes. Which one you get depends on how you load it:"))
    s.append(table([
        ["", "ARA mode", "Real-time mode"],
        ["How you load it", "As an ARA extension on an audio clip (Studio One, Cubase/Nuendo, REAPER, Cakewalk)",
         "As a normal insert effect on a track (any VST3 DAW)"],
        ["What it sees", "The whole take at once, before you press play", "The audio as it plays"],
        ["Editor", "Take view with waveform, gain curve, every detected event and a spectral editor",
         "Live loudness history, rider gain, event lanes and meters"],
        ["Editing", "Per-event bypass and amounts, drawn gain, spectral selections, undo history",
         "Knobs only"],
        ["Latency", "None (playback is rendered ahead)", "About 40 ms, reported to and compensated by the DAW"],
        ["Extras", "", "Sidechain rider: keep the vocal at a fixed level relative to the music"],
    ], [30 * mm, 70 * mm, 70 * mm]))
    s.append(Spacer(1, 6))
    s.append(P("<b>Use ARA mode for editing and mixing recorded vocals</b>: it is the most precise, because it "
               "analyses the whole take. <b>Use real-time mode while tracking</b>, on live inputs, or in a DAW "
               "without ARA.", note))
    s.append(P("What it fixes", h2))
    s += bullets([
        "<b>Level</b>: an automatic rider brings every phrase to your target loudness, within a range you set.",
        "<b>Breaths</b>: turned down by the amount you choose, with smooth fades.",
        "<b>Sibilance</b>: harsh “s” and “sh” sounds are de-essed only where they occur.",
        "<b>Plosives</b>: low-frequency “p” and “b” pops are filtered out on the pop only.",
        "<b>Mouth clicks</b>: repaired by rebuilding the few milliseconds around them.",
        "<b>Room reverb</b>: the late reverb tail is reduced; the voice keeps its body.",
        "<b>Noise and bleed</b>: steady background noise is reduced and gaps are cleaned up.",
        "<b>Anything else</b> (a cough, a chair creak): select it in the spectral editor and turn it down.",
    ])
    s.append(PageBreak())

    # ---- 2 Installation
    s.append(P("2. Installation", h1))
    s.append(P("Requirements", h2))
    s += bullets([
        "Windows 10 or 11, 64-bit.",
        "A VST3 host. For ARA mode: Studio One 5 or later, Cubase/Nuendo 12 or later, REAPER 6 or later, "
        "or Cakewalk by BandLab / Sonar.",
        "About 15 MB of disk space.",
    ])
    s.append(P("Using the installer", h2))
    s += bullets([
        "Close your DAW.",
        "Run <b>Vocal-" + VERSION + "-Windows-x64-Setup.exe</b>.",
        "The installer is not yet code-signed, so Windows may show “Windows protected your PC”. Click "
        "<b>More info</b>, then <b>Run anyway</b>.",
        "Follow the steps. The plug-in is installed to <b>C:\\Program Files\\Common Files\\VST3\\Vocal.vst3</b>, "
        "the standard folder every VST3 DAW scans. A copy of the DAW setup guide is also installed.",
        "Start your DAW and rescan plug-ins if Vocal does not appear (see chapter 3).",
    ])
    s.append(P("There is only one plug-in file. The VST3 and ARA versions are the same file, so your DAW lists "
               "Vocal once. Installing a newer version replaces the old one in place; your projects keep their "
               "settings.", note))
    s.append(P("Without the installer", h2))
    s.append(P("You can also unzip <b>Vocal-VST3-ARA-Windows-x64-build-….zip</b> and copy the <b>Vocal.vst3</b> "
               "folder into <b>C:\\Program Files\\Common Files\\VST3\\</b>."))
    s.append(P("Uninstalling", h2))
    s.append(P("Windows <b>Settings → Apps → Installed apps → Vocal → Uninstall</b>. This removes the plug-in "
               "file. Your projects keep their Vocal settings in case you reinstall."))
    s.append(PageBreak())

    # ---- 3 DAW setup
    s.append(P("3. Loading Vocal in your DAW", h1))
    s.append(table([
        ["DAW", "Rescan plug-ins", "ARA mode (on a clip)", "Real-time mode (insert)"],
        ["Studio One 5+", "Options → Locations → VST Plug-ins → Reset Blacklist, then restart",
         "Select an audio event → Event menu → Vocal (or right-click the event → Audio → Vocal)",
         "Drag Vocal from Browser → Effects onto an insert slot"],
        ["Cubase / Nuendo 12+", "Studio → VST Plug-in Manager → Update Plug-in Information",
         "Select an audio event → Audio → Extensions → Vocal; the editor opens in the lower zone",
         "Inspector → Inserts → Vocal"],
        ["REAPER 6+", "Options → Preferences → Plug-ins → VST → Re-scan",
         "Enable ARA in Preferences → Plug-ins → ARA. Select an item, open Item FX (Shift+E), add “VST3: Vocal”",
         "Track FX → add “VST3: Vocal”"],
        ["Cakewalk / Sonar", "Preferences → File → VST Settings → Scan",
         "Right-click a clip → Region FX → Create Vocal Region FX", "Track FX bin → Audio FX → Vocal"],
        ["Bitwig, Ableton Live, FL Studio, Reason, Ardour…", "Use the DAW’s plug-in rescan", "Not available (no ARA)",
         "Add Vocal as an insert effect"],
    ], [27 * mm, 42 * mm, 58 * mm, 43 * mm]))
    s.append(Spacer(1, 8))
    s.append(P("Pro Tools (AAX) and macOS are not supported in this version.", small))
    s.append(P("When ARA mode is active, the header of the plug-in window says <b>ARA</b> in blue. When it runs "
               "as an insert, it says <b>REAL-TIME</b> in orange.", note))
    s.append(PageBreak())

    # ---- 4 Interface
    s.append(P("4. The interface", h1))
    s.append(shot("gain.png", "ARA mode, gain lane. Top to bottom: header, toolbar, event strip, take view, knob panel."))
    s.append(table([
        ["Area", "What it shows"],
        ["Header", "Mode (ARA / REAL-TIME), a one-line summary of the take (phrases, events processed, input loudness, "
                   "room), and the version. Hover the summary in ARA mode to see how long the take took to analyse "
                   "and render."],
        ["Toolbar", "Left: view and tools (ARA) or Sidechain (real-time). Right: Undo, Redo, History (ARA), A, B, "
                    "A>B and Delta."],
        ["Main view", "ARA: the take, with the gain curve or the spectrogram. Real-time: loudness history and meters."],
        ["Knob panel", "Leveler, Clean-up, Restore and Output. The same knobs work in both modes."],
    ], [30 * mm, 140 * mm]))
    s.append(P("Knobs", h2))
    s += bullets([
        "Every knob moves in whole steps of 1 (1 LUFS, 1 dB or 1 %), whether you drag, type or scroll.",
        "One mouse-wheel notch moves exactly one step. Trackpad scrolling adds up to whole steps.",
        "Double-click a knob to reset it to its default. Hover it for a tooltip.",
        "All knobs can be automated by the DAW.",
    ])
    s.append(P("Window size", h2))
    s.append(P("Drag the corner to resize the window, from 800 × 500 up to 3840 × 2160. The size is saved with "
               "the project. On narrow windows, the spectral tools move to a second toolbar row."))
    s.append(PageBreak())

    # ---- 5 Controls reference
    s.append(P("5. Controls reference", h1))
    s.append(P("Leveler", h2))
    s.append(table([
        ["Knob", "Range", "Default", "What it does"],
        ["Target", "−40 to 0 LUFS", "−18 LUFS", "The loudness every phrase is brought to."],
        ["Range", "0 to 24 dB", "12 dB", "The most the leveler may boost or cut. 0 dB turns the leveler off."],
        ["Speed", "0 to 100 %", "50 %", "How closely the level follows the voice. Low: smooth, phrase by phrase. "
                                          "High: word by word and syllable by syllable."],
        ["Preserve", "0 to 100 %", "30 %", "How much of the singer’s own dynamics to keep. 0 % levels everything "
                                             "flat; higher keeps more of the performance."],
        ["SC Offset", "−12 to +12 dB", "0 dB", "Real-time mode with Sidechain on: the vocal level relative to the "
                                                "music on the sidechain input."],
    ], [22 * mm, 27 * mm, 20 * mm, 101 * mm]))
    s.append(P("The leveler never boosts the gaps between phrases, so noise and breaths are not pulled up.", small))
    s.append(P("Clean-up", h2))
    s.append(table([
        ["Knob", "Range", "Default", "What it does"],
        ["Breath", "−40 to 0 dB", "−10 dB", "Gain on detected breaths, with smooth fades inside the breath. 0 dB "
                                            "leaves breaths alone."],
        ["Sibilance", "−24 to 0 dB", "−4 dB", "De-esser: gain on the band above about 4 kHz during “s” and “sh” "
                                             "sounds only."],
        ["Plosive", "0 to 100 %", "80 %", "Removes low-frequency pops from “p” and “b” with a high-pass "
                                          "(60–180 Hz) on the pop only."],
        ["Word Click", "0 to 100 %", "40 %", "Sensitivity for mouth clicks inside words. 0 % repairs none."],
        ["Gap Click", "0 to 100 %", "70 %", "Sensitivity for clicks between phrases (lip smacks, tongue clicks)."],
    ], [22 * mm, 27 * mm, 20 * mm, 101 * mm]))
    s.append(P("Restore", h2))
    s.append(table([
        ["Knob", "Range", "Default", "What it does"],
        ["De-reverb", "0 to 100 %", "0 %", "Reduces the late room reverb (after about 50 ms), using the room’s "
                                          "reverb time measured from the take. Early reflections stay, so the voice "
                                          "keeps its body."],
        ["Isolate", "0 to 100 %", "0 %", "Reduces steady background noise (hiss, hum, air conditioning) and turns "
                                        "down bleed and noise between phrases."],
    ], [22 * mm, 27 * mm, 20 * mm, 101 * mm]))
    s.append(P("At 0 %, De-reverb and Isolate leave the audio untouched. Raise them gradually and use Delta to "
               "check you are only removing room and noise.", small))
    s.append(P("Output", h2))
    s.append(table([
        ["Knob", "Range", "Default", "What it does"],
        ["Output", "−24 to +24 dB", "0 dB", "Final gain after all processing."],
    ], [22 * mm, 27 * mm, 20 * mm, 101 * mm]))
    s.append(PageBreak())

    # ---- 6 ARA mode
    s.append(P("6. ARA mode: editing a take", h1))
    s.append(P("When you open Vocal on a clip, it reads and analyses the whole take. The header shows "
               "“Analysing take…” for a moment (about one second per minute of audio), then the summary. "
               "Playback uses the processed take straight away; edits are applied within a fraction of a second."))
    s.append(P("The event strip", h2))
    s.append(P("The rows above the waveform show every detected event: <b>breaths</b>, <b>sibilants</b>, "
               "<b>plosives</b> and <b>clicks</b>. Solid markers are being processed; outlined markers are left "
               "alone; hatched markers are bypassed by you."))
    s += bullets([
        "<b>Click</b> a marker to bypass it, or to bring it back.",
        "<b>Right-click</b> for Automatic, Bypass or Always repair, amount presets, or Reset this event.",
        "<b>Mouse wheel</b> over a breath, sibilance or plosive marker changes that one event’s amount by 1 % per "
        "notch (0–200 % of the knob setting).",
        "<b>Hover</b> a marker to see exactly what is done to it.",
    ])
    s.append(P("The gain lane", h2))
    s.append(P("Click <b>Gain</b> (or press G). The white line is the leveler’s gain over time. The bright "
               "waveform is the processed take; the dim one is the original."))
    s += bullets([
        "<b>Draw</b>: drag across the take to draw your own gain; the height is the gain in dB.",
        "<b>Lock</b>: drag over a passage to freeze its current gain, so knob changes no longer move it.",
        "<b>Reset</b>: drag over a passage to return it to the automatic gain.",
        "<b>Fit</b> (or F, or double-click) zooms to the whole take. The mouse wheel scrolls; Ctrl + wheel zooms.",
    ])
    s.append(PageBreak())
    s.append(P("The spectral editor", h2))
    s.append(shot("spectral.png", "Spectral editor. The shaded areas are selections: a box around a whistle tone (about 3 s) and a "
                  "brushed area over a chair squeak (about 3.8 s)."))
    s.append(P("Click <b>Spectral</b> (or press S) to see the take as a spectrogram: time from left to right, "
               "frequency from bottom to top. Use it for coughs, chair creaks, phone buzz and other noises the "
               "automatic modules don’t catch."))
    s.append(table([
        ["Tool / option", "What it does"],
        ["Brush", "Paint a selection over the noise."],
        ["Lasso", "Draw round the noise to select it."],
        ["Erase", "Paint parts of selections away."],
        ["Attenuate", "New selections are turned down by the amount on the bar (−96 to 0 dB)."],
        ["Interpolate", "New selections are rebuilt from the audio just before and after them. Best for short "
                        "noises over a steady sound. It only ever lowers the level."],
        ["After", "Shows the processed spectrogram, so you can check the result."],
    ], [30 * mm, 140 * mm]))
    s.append(Spacer(1, 6))
    s += bullets([
        "Hover a selection to see what it does. The mouse wheel changes its attenuation by 1 dB.",
        "Right-click a selection to switch its action, pick a preset or delete it.",
        "Audio outside the selection is untouched, and the edges are crossfaded, so there are no clicks.",
    ])
    s.append(PageBreak())

    # ---- 7 Real-time mode
    s.append(P("7. Real-time mode", h1))
    s.append(shot("realtime.png", "Real-time mode with the sidechain rider on.", width=140 * mm))
    s.append(P("As an insert, Vocal processes the audio as it plays. All the knobs work as in ARA mode."))
    s.append(P("The display", h2))
    s += bullets([
        "<b>LUFS graph</b>: the last 8 seconds of output (blue) and input (grey) loudness, with the target (dashed).",
        "<b>Rider gain</b>: green when the leveler boosts, red when it cuts.",
        "<b>Event lanes</b>: voice, breaths, sibilants and plosives as they are detected.",
        "<b>Meters</b>: input, output, voice and sidechain loudness, and the rider gain.",
        "<b>Readouts</b>: room reverb time (“learning…” until the first clear decay), noise floor, clicks "
        "repaired, sidechain status, latency and the plug-in’s CPU load.",
    ])
    s.append(P("Sidechain rider", h2))
    s.append(P("Press <b>Sidechain</b> and route a music or backing bus to Vocal’s sidechain input. The target "
               "then follows the loudness of the music, so the vocal stays at a fixed level relative to it: "
               "louder in the chorus, quieter in the verse. <b>SC Offset</b> sets how far above or below the "
               "music the vocal sits. The <b>Sidechain</b> readout says “following”, “no signal” or “no input”."))
    s.append(P("In REAPER, give the track 4 channels and send the music to channels 3/4. In Cubase and Studio "
               "One, use the sidechain button in the plug-in window header.", small))
    s.append(P("Latency", h2))
    s.append(P("Real-time mode looks ahead so it can catch clicks and start gain moves before each event. This "
               "gives a fixed latency of <b>39.3 ms</b> at 48, 96 and 192 kHz and <b>41.2 ms</b> at 44.1 kHz. "
               "Vocal reports it to the DAW, which compensates automatically. Bypass keeps the same delay, so the "
               "track stays in time when you switch it on and off. For monitoring while recording, use the DAW’s "
               "low-latency monitoring mode or bypass Vocal on the input."))
    s.append(PageBreak())

    # ---- 8 Workflow
    s.append(P("8. Workflow tools", h1))
    s.append(P("Undo and history (ARA mode)", h2))
    s.append(P("Every edit is a step you can undo: knob moves, drawn gain, event bypasses and amounts, and "
               "spectral selections. Hover <b>Undo</b> or <b>Redo</b> to see which step they apply to."))
    s += bullets([
        "<b>Undo</b>: Ctrl+Z. <b>Redo</b>: Ctrl+Shift+Z or Ctrl+Y.",
        "<b>History</b> lists every step. Click one to jump straight back (or forward) to it. "
        "“Start” is before the first edit.",
        "One drag, or a run of mouse-wheel notches on the same control, counts as one step.",
        "The history keeps the last 200 steps for the whole project. It lasts until you close the project; "
        "the edits themselves are saved.",
    ])
    s.append(P("A/B compare", h2))
    s.append(P("<b>A</b> and <b>B</b> are two complete sets of knob settings. Click the other letter to switch. "
               "The first time you switch, the new set starts as a copy of the current one, so you can change "
               "one thing and compare. <b>A>B</b> (or <b>B>A</b>) copies the active set over the other. Both sets "
               "are saved with the project. A/B covers the knobs only; drawn gain and event and spectral edits "
               "stay as they are."))
    s.append(P("Delta: hear what is removed", h2))
    s.append(shot("delta.png", "Delta on: the header badge reminds you that you are hearing only what is removed.",
                  width=120 * mm))
    s.append(P("Press <b>Delta</b> to hear only what Vocal takes out: the breaths, clicks, sibilance, room and "
               "noise. The level riding is left out, so you don’t hear the leveler as “removed” audio. If you "
               "can hear the voice itself in Delta, a setting is too strong. Delta fades in and out without a "
               "click, and the header shows <b>DELTA: REMOVED ONLY</b> while it is on."))
    s.append(KeepTogether([P("Keyboard shortcuts", h2), table([
        ["Key", "Action"],
        ["Ctrl+Z", "Undo"],
        ["Ctrl+Shift+Z / Ctrl+Y", "Redo"],
        ["G", "Gain lane"],
        ["S", "Spectral editor"],
        ["F", "Zoom to fit the whole take"],
    ], [50 * mm, 120 * mm]), P("Click inside the Vocal window first, so it has keyboard focus.", small)]))
    s.append(PageBreak())

    # ---- 9 Quick start
    s.append(P("9. A typical session", h1))
    steps = [
        "Open Vocal as an ARA extension on the lead vocal clip and wait for the analysis to finish.",
        "Set <b>Target</b> to where the vocal should sit (−18 LUFS is a good start) and <b>Range</b> to how "
        "much correction you allow.",
        "Play a busy section. Raise <b>Speed</b> if quiet words still drop out; lower it if the leveling "
        "sounds busy. Raise <b>Preserve</b> to keep more of the performance.",
        "Set <b>Breath</b> by ear (−10 to −20 dB sounds natural; −40 dB removes breaths almost completely).",
        "Set <b>Sibilance</b> until the “s” sounds stop jumping out. Use <b>Delta</b> to check you are not "
        "taking the top off the voice.",
        "If the room is audible, raise <b>De-reverb</b> slowly. For hiss or hum, raise <b>Isolate</b>.",
        "Scan the event strip. Bypass any breath you want to keep for the feel, or a click that is part of a "
        "word.",
        "Fix anything left over (a cough, a creak) in the <b>spectral editor</b>.",
        "Draw gain by hand where you want a word louder or softer than the leveler chose.",
        "Use <b>A/B</b> to compare a gentle and a strong setting before you commit.",
    ]
    for i, t in enumerate(steps, 1):
        s.append(Paragraph(t, bullet, bulletText="%d." % i))
    s.append(PageBreak())

    # ---- 10 Troubleshooting
    s.append(P("10. Troubleshooting", h1))
    faq = [
        ("Vocal does not appear in my DAW.",
         "Check that C:\\Program Files\\Common Files\\VST3\\Vocal.vst3 exists, then rescan plug-ins (chapter 3). "
         "Make sure the DAW scans the standard VST3 folder."),
        ("Vocal appears twice.",
         "An older copy is in another VST3 folder. Delete it and rescan."),
        ("I can’t find the ARA option.",
         "Your DAW must support ARA 2 (chapter 3). In REAPER, enable ARA in Preferences → Plug-ins → ARA. As a "
         "normal insert, Vocal always runs in real-time mode."),
        ("“Analysing take…” never finishes.",
         "The clip’s sample rate must match the project’s. Convert the file, or change the project rate."),
        ("The track is late or early.",
         "Real-time mode has about 40 ms of latency. Make sure the DAW’s plug-in delay compensation is on."),
        ("“Sidechain: no input”.",
         "Route a bus to Vocal’s sidechain input (chapter 7). “No signal” means the input is connected but "
         "silent."),
        ("The voice sounds thin or lispy.",
         "Sibilance or De-reverb is too strong. Turn on Delta: if you can hear words, back the knob off."),
        ("Ctrl+Z undoes something in my DAW instead.",
         "Click inside the Vocal window first, or use the Undo button."),
        ("Windows warns about the installer.",
         "The installer is not code-signed yet. Click More info → Run anyway."),
    ]
    for q, a in faq:
        s.append(KeepTogether([P("<b>" + q + "</b>", body), P(a, ParagraphStyle("ans", parent=body, leftIndent=10))]))

    # ---- 11 Specifications
    s.append(P("11. Specifications", h1))
    s.append(table([
        ["", ""],
        ["Format", "VST3 with ARA 2 extension, one file (Vocal.vst3)"],
        ["Platform", "Windows 10 / 11, 64-bit"],
        ["Channels", "Mono or stereo; optional stereo sidechain input (real-time mode)"],
        ["Sample rates", "44.1 to 192 kHz"],
        ["Latency", "ARA mode: 0. Real-time mode: 41.2 ms at 44.1 kHz, 39.3 ms at 48/96/192 kHz"],
        ["CPU (real-time)", "About 3 % of one core at 48 kHz stereo, 6–8 % at 96 kHz"],
        ["Analysis (ARA)", "About 1 second per minute of 48 kHz audio"],
        ["Processing", "Classical signal processing; no machine-learning models"],
        ["Saved with the project", "All knob settings, A/B, window size; in ARA mode every per-take edit"],
    ], [42 * mm, 128 * mm], header=False))

    doc = Doc(str(OUT), pagesize=A4, leftMargin=20 * mm, rightMargin=20 * mm, topMargin=22 * mm,
              bottomMargin=20 * mm, title="Vocal User Manual", author="Vocal", subject="User manual, version " + VERSION)
    doc.multiBuild(s, onFirstPage=cover, onLaterPages=page)
    print("wrote", OUT)


if __name__ == "__main__":
    build()
