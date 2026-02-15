minart -- Minimalistic ASCII Art Generator
===

minart is a command line tool that converts images into ASCII art. It abstracts visual data into text, detecting the edges of objects to transform them into characters.

I wanted to build a tool that abstracts images into text structures based on the available detail. The idea is to capture general shapes when the character count is limited, and gradually add details and complex shapes as the resolution increases.

So what it does?

1. It uses `stb_image` to load the source image and `true_type` to convert a font into character bitmaps.
2. It evolves a grid of characters to match the input image:
    * It starts with random characters.
    * It mutates the grid by changing characters.
    * It compares the similarity between the image edge blocks and the character bitmaps.
3. It saves the best solution state to a binary file.

Examples
---

Here is the evolution of Lenna. 

At a lower resolution (left, `--scale 0.2`) the tool captures the general structure and primary edges.

With higher resolution (right, `--scale 0.5`) the tool captures more details and complex edges.

<img width="49%" alt="lenna-low" src="https://github.com/user-attachments/assets/2331f086-f572-4f96-ada8-826227d1d341" />
<img width="49%" alt="lenna-high" src="https://github.com/user-attachments/assets/44517711-fca3-4f37-b948-8b97a00e4975" />

How to build?
---

The project relies on `stb_image` and `stb_truetype`. Ensure you have these headers in an `include/` directory.

You can compile it using standard GCC:

    gcc -o minart minart.c -lm

or with `Makefile`:

    make

How to run the program?
---

Basic usage requires an input image and a path for the binary file (used to pause/resume):

    ./minart lenna.png /tmp/lenna.bin

Common options:

    --width <int>: Set the specific width in characters.

    --scale <float>: Set scale factor (0.0 - 1.0) instead of fixed dimensions.

    --restart: Start a fresh run, ignoring any saved state.

For additional options run the program without arguments to see the full help menu.

Have fun!
