# Similar looks

**Find similar looks** lists the videos of the collection whose light and color are like a clip's, closest first. It
goes by how a picture looks and not by what is in it. This document owns it; [model_looks.h](../src/model_looks.h) is
its interface.

## What it shows

- **Find similar looks** is on a video's menu and in Tools, and goes by the whole clip. **Find similar looks to this
  moment**, on the menu of the picture that plays, goes by the one frame shown, paused or not, and leaves full screen for
  the list. The results are an ordinary listing of one entry a clip, so
  selecting, tagging, playing one after another and full screen are as in any other.
- The starting clip is the first picture, marked **Starting clip** in its corner. Each match shows the frame that matched,
  and in the corner when that is: **at 0:14**; a match of whole clips has no moment to say. The frame is read as its tile
  is painted; until it comes, the clip's own thumbnail shows. Nothing is written under a picture, so that each has all of
  its tile.
- Over the picture pointed at stand the clip's name and both moments: **Matches at 0:14, starting clip at 0:03**; the
  starting clip's own corner then says that moment too, as it is another for each match.
- The strip above the list holds the number of matches, the slider from **Very close** to **Loosely alike**, the switch
  between pictures and a list, and **Options**, which unfolds the rest: a
  switch each for **Brightness**, **Warmth**, **Colors**, **Contrast** and **Layout**, the last off until it is asked
  for. Each change lists again at once. With all of them off nothing is compared, and the strip says so, folded or not.
  The strip is all the heading there is: the address says which clip it began with, and the order is always the same.
- **Compare** chooses **Best moments**, the closest pair of frames of the two clips, or **Whole clips**, where every look
  of either clip must have its like in the other, in any order.
  A search that began with one moment has only that to compare, so it goes by best moments.
- The options hold until the program closes. **Close similar looks**, at the top right of the window where
  **Close Faces** is in Faces, goes back in one step to what was
  listed before the first search for looks. Parent leaves it for the folder of the starting clip, with that clip chosen. Back leaves the search as it leaves any other, and the strip goes with it.
- As text, the search is `looks:` and the clip's path, and `moment:` and its milliseconds where it began with one.

Only videos in the collection are listed, and words added to the search narrow nothing.

## Playing

**Matching clip starts at** chooses where a match begins when it is opened: **Matching moment** or **Beginning**. It is remembered.
A match of the whole clip has no moment and plays from the beginning, as the starting clip does. While a match of one
moment is shown, its timeline is marked there, whichever is chosen.

## What is measured

A frame is decoded to fit 128 by 128 pixels, black bars around it are left out, and its pixels are measured in CIE
L\*a\*b\*:

| Switch | Measures |
| --- | --- |
| Brightness | The mean and the median lightness |
| Warmth | The mean of blue to yellow, and of green to magenta |
| Colors | The share of the frame in each of 12 hues, and in none; a faint color counts partly as none |
| Contrast | The spread of the lightness, and the range between its tenth and ninetieth percentiles |
| Layout | How far the lightness and color of each of 6 by 6 parts of the frame, as shown, are from the frame's mean |

Layout leaves how light or warm the whole frame is to the other switches, so a darker picture laid out alike is alike by
it. 6 by 6 lists fewer clips that are laid out otherwise than 4 by 4 does, and on a collection of 6,900 clips it found the
rest of the clip a frame came from as often. On 37 sample pictures it told those moved a little apart better, and lost
more of those moved a lot.

Each switch that is on gives a difference from 0 to 1, and the distance of two frames is the greatest of them times 100, so
each has to match by itself and a good match of one does not make up for a poor one of another. A frame
that is nothing but black or white, as in a fade, is left out unless its clip holds nothing else. `df_look_limit` turns
the slider into the greatest distance listed: on that collection about 200 clips where the slider begins, and two in
three at Loosely alike.

Up to 12 frames are read of a clip, spread over its length: the first key frame of each twelfth, as a key frame decodes
alone. A clip with too few key frames has six frames decoded instead, which takes longer.

## What is kept

Nothing is read until the first time similar looks are asked for; the setting `looks.enabled` remembers that. From then
on `DF_QUEUE_LOOKS` reads the collection's videos in the background, one at a time: the starting clip first, then its
folder, then the rest. Files are only read, never written.

- What is read is kept in the index's database, in `item_looks`: 457 bytes a frame, with the file's modified time. A clip
  is read again only when its file changes. A change of metadata by Diffractor keeps the pictures, so it moves the time
  on (`df_looks_restamp`), and a file renamed or moved keeps its record (`df_looks_moved`).
- The layout is kept in 12 by 12 parts, which divides into 3, 4 and 6, so what it is compared in can change with no clip
  read again. A record from before it was kept serves the other switches until its clip is read once more.
- All of it is held in memory, under `df_looks`' `rw`, and a search compares every clip there: thousands take
  milliseconds.
- Reading stops while something plays, and for three seconds after, so the player has the drive to itself; only the
  starting clip is read then. It waits for the index's own scan, and shares the faces' scan gate, so a drive that seeks
  serves one reader at a time.
- Closing the program loses nothing: what was read is stored every eight clips, and the next session reads the rest.
- While clips are still being read, the strip counts them and the list fills in every second and a half.
- A video that cannot be read is passed over until the program starts again.
