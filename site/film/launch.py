"""Render at 24 fps, then composite the three real application captures with FFmpeg."""
from pathlib import Path
import numpy as np
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
from manim import *

PUBLIC = Path(__file__).resolve().parents[1] / 'public'
PAPER, BLACK, RED = '#fff4df', '#101115', '#ff4a21'
CYAN, BLUE, GOLD = '#32ebd0', '#156aff', '#ffcc27'
UNIT = 1 / 90


def at(x, y):
    return np.array([(x - 640) * UNIT, (360 - y) * UNIT, 0])


def label(words, width, x, y, color=BLACK, mono=False):
    face = 'DejaVu Sans Mono' if mono else 'Inter Tight'
    word = Text(words, font=face, weight=BOLD, color=color, font_size=64,
                disable_ligatures=True)
    word.width = width * UNIT
    return word.move_to(at(x + width / 2, y))


def box(w, h, x, y, color):
    return Rectangle(width=w * UNIT, height=h * UNIT, stroke_width=0,
                     fill_color=color, fill_opacity=1).move_to(at(x, y))


def crosses(color):
    return VGroup(*(VGroup(box(21, 2, x, y, color), box(2, 21, x, y, color))
                    for x in (35, 1245) for y in (34, 686)))


def iris():
    rng = np.random.default_rng(8)
    rings = VGroup(Circle(radius=2.87, color=BLACK, stroke_width=3),
                   Circle(radius=2.72, stroke_width=0, fill_color=CYAN, fill_opacity=1))
    rays = VGroup()
    for j in range(120):
        a = TAU * j / 120
        axis = np.array([np.cos(a), np.sin(a), 0])
        rays.add(Line(axis * rng.uniform(1.05, 1.6), axis * rng.uniform(2.18, 2.71),
                      stroke_width=rng.uniform(1, 6), color=BLUE if j % 4 == 0 else BLACK))
    pupil = VGroup(Dot(radius=1.22, color=BLACK),
                   Dot(LEFT * .49 + UP * .57, radius=.23, color=PAPER))
    return VGroup(rings, rays, pupil)


class Launch(Scene):
    def construct(self):
        font = TTFont(PUBLIC / 'inter-tight.woff2')
        font.flavor = None
        instantiateVariableFont(font, {'wght': 780}, inplace=True)
        font.save('film-inter.ttf')
        with register_font('film-inter.ttf'):
            self.opening()
            self.chapter(1, 'Hax8', ['Change', 'the accent.'], 'SCRIPTED EDIT', '#bb90ff', 8)
            self.chapter(2, 'Haxterminal', ['Open a', 'shell drawer.'], 'INLINE WEB APP', CYAN, 7)
            self.chapter(3, 'Haxbrowser', ['Follow links', 'by key.'], 'VIM HINTS', '#76baff', 9)
            self.closing()

    def opening(self):
        self.camera.background_color = PAPER
        eye = iris().move_to(at(966, 353))
        center = eye.get_center()
        rings, rays, pupil = eye
        arcs = VGroup(*(Arc(radius=r, start_angle=a, angle=length, arc_center=center,
                          color=color, stroke_width=width)
                        for r, a, length, color, width in
                        [(3.25, .4, 3.2, RED, 43), (3.46, 3.65, 1.82, BLUE, 15),
                         (3.72, -1.6, 4.74, BLACK, 2)]))
        stamp = label('HAX   /   PRESENTS', 211, 77, 207, mono=True)
        title = label('Hax Suite', 539, 77, 339)
        print_bar = VGroup(*(box(46, 14, 100+i*46, 470, c)
                             for i,c in enumerate([BLUE, CYAN, GOLD, RED, BLACK])))
        self.add(crosses(BLACK))
        self.play(GrowFromCenter(rings), GrowFromCenter(pupil), Create(arcs),
                  FadeIn(stamp, shift=RIGHT*.25), run_time=.5)
        self.play(FadeIn(rays, scale=.7), FadeIn(title, shift=RIGHT*.45),
                  LaggedStartMap(FadeIn, print_bar, lag_ratio=.14), run_time=.5)
        self.play(Rotate(rays, PI*.34, about_point=center), Rotate(arcs, -PI*.32, about_point=center),
                  pupil.animate.scale(1.26), run_time=1.5)
        self.play(pupil[0].animate.scale(11), FadeOut(pupil[1]), run_time=.5)
        self.clear()

    def chapter(self, index, name, lines, caption, accent, duration):
        self.camera.background_color = BLACK
        icon = ImageMobject(str(PUBLIC / (name.lower()+'-192.png')))
        icon.width = 102 * UNIT
        icon.move_to(at(103, 164))
        tag = label(f'0{index}   /   HAX SUITE', 198, 56, 54, color=accent, mono=True)
        nameplate = label(name, min(len(name)*26,278), 56, 275, color=accent)
        heading = VGroup(*(label(line, len(line)*min(27, 279/max(map(len,lines))),
                                56, 392+i*66, color=PAPER) for i,line in enumerate(lines)))
        note = label(caption, len(caption)*13, 56, 605, color=PAPER, mono=True)
        slate = VGroup(box(870, 546, 816, 360, accent), box(864, 540, 816, 360, '#14151a'))
        rail = box(1170, 3, 640, 670, '#404047')
        line = Line(at(55,670), at(1225,670), stroke_width=5, color=accent)
        self.add(rail, tag)
        self.play(FadeIn(icon, shift=UP*.16), FadeIn(nameplate, shift=UP*.16),
                  FadeIn(slate, shift=LEFT*.25), run_time=.25)
        self.play(LaggedStart(*[FadeIn(t, shift=RIGHT*.33) for t in heading], lag_ratio=.35),
                  FadeIn(note), run_time=.5)
        self.play(Create(line, rate_func=linear), run_time=duration-1)
        self.play(FadeOut(Group(*self.mobjects)), run_time=.25)
        self.clear()

    def closing(self):
        self.camera.background_color = PAPER
        icons = Group(*(ImageMobject(str(PUBLIC / (app+'-192.png'))).scale(.82)
                        for app in ('hax8','haxterminal','haxbrowser')))
        icons.arrange(RIGHT, buff=.18).move_to(at(640,195))
        title = label('Hax Suite', 630, 325, 389)
        url = label('gethax.piprocess.org', 415, 432, 543, mono=True)
        self.add(crosses(BLACK))
        self.play(LaggedStart(*(FadeIn(i, shift=UP*.36) for i in icons), lag_ratio=.23),
                  FadeIn(title, scale=.96), run_time=.5)
        self.play(FadeIn(url, shift=UP*.16), Create(Line(at(432,578), at(847,578),
                  color=RED, stroke_width=7)), run_time=.5)
        self.wait(2)
