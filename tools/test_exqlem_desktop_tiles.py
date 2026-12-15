"""Unit tests for screenshot-derived CATWM tile identity."""
import unittest
from PIL import Image,ImageDraw
from exqlem_desktop_dev import tiles,FOCUSED,UNFOCUSED,changed_pixels,light_window


def screen(boxes):
    im=Image.new("RGB",(528,320))
    d=ImageDraw.Draw(im)
    for (l,t,r,b),focus in boxes:
        d.rectangle((l,t,r-1,b-1),outline=FOCUSED if focus else UNFOCUSED,width=2)
    return im


class TileTest(unittest.TestCase):
    def test_new_terminal_does_not_imply_focus(self):
        boxes=[((4,4,314,320),True),((318,4,524,160),False),((318,164,524,320),False)]
        self.assertEqual(tiles(screen(boxes)),boxes)
        self.assertFalse(tiles(screen(boxes))[-1][1])

    def test_actual_focus_moves_to_app(self):
        boxes=[((4,4,314,320),False),((318,4,524,160),False),((318,164,524,320),True)]
        im=screen(boxes)
        ImageDraw.Draw(im).line((325,172,510,310),fill=(255,0,0))
        self.assertEqual(tiles(im),boxes)

    def test_cursor_change_is_not_dino_animation(self):
        box=(318,164,524,320)
        a=screen([(box,True)])
        b=a.copy()
        ImageDraw.Draw(b).rectangle((340,180,345,192),fill=(206,0,0))
        self.assertLess(changed_pixels(a,b,box),180)
        self.assertFalse(light_window(b,box))
        ImageDraw.Draw(b).rectangle((320,166,521,317),fill="white")
        self.assertTrue(light_window(b,box))
        self.assertGreater(changed_pixels(a,b,box),180)


if __name__=="__main__":
    unittest.main()
