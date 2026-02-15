/* 
 * MIT License
 *
 * Copyright (c) 2026 Lorenzo Sabatino
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <math.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_FAILURE_USERMSG
#include "include/stb_image.h"

#ifdef MINART_DEBUG
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "include/stb_image_write.h"
#endif

#define STB_TRUETYPE_IMPLEMENTATION
#include "include/stb_truetype.h"

#define STBI_ORIG_CHANNELS 0 // Keep the image's original channel count.
#define GRAY_CHANNELS 1
#define GRAY_ALPHA_CHANNELS 2
#define RGB_CHANNELS  3
#define RGBA_CHANNELS 4

#define FIRST_CHAR_CODE 32
#define LAST_CHAR_CODE  126

#define FONT_HEIGHT 24
#define FONT_WIDTH  12
#define FONT_ASPECT_RATIO ((float)FONT_HEIGHT / (float)FONT_WIDTH)

#define COORD_TO_INDEX(x, y, width) ((y)*(width) + (x))

/* Return the first channel byte of the pixel at x,y. */
#define IMAGE_AT(img, x, y) (img)->pixels[COORD_TO_INDEX(x, y, (img)->w) * \
    (img)->ch]

/* Return the x,y value from the matrix. */
#define MATRIX_AT(mat, x, y) (mat)->data[COORD_TO_INDEX(x, y, (mat)->w)]

/* Return a random number in range [a, b]. 
 * The function uses the C rand() function so a previous call to srand() is
 * expected. */
#define RAND_IN_RANGE(a, b) (rand() % ((b) - (a) + 1) + (a))

/* Return the index position of the character from FIRST_CHAR_CODE. */
#define GET_CHAR_INDEX(c) ((int)(c) - FIRST_CHAR_CODE)

struct termios orig_termios;

/* Configurable options. */
int opt_width  = -1;    // Number of horizontal characters.
int opt_height = -1;    // Number of vertical characters.
float opt_scale = 0.5f; // Scale factor.
int opt_color = 0;      // Show colors.
char *opt_output = NULL;
char *opt_font = "fonts/inconsolata.ttf";
int opt_sleep = 0;
int opt_restart = 0;    // 0 resume from .bin file, 1 start a fresh run.

/* Represent a matrix. */
typedef struct {
    float *data;
    int w, h;
} Matrix;

/* Represent an image. */
typedef struct {
    unsigned char *pixels;
    int w, h;
    int ch;
} Image;

/* Represent an RGB color. */
typedef struct {
    unsigned char r, g, b;
} Color;

/* Represent a block cache. */
typedef struct {
    float **blocks;
    size_t block_count;
} BlockCache;

/* Represent a solution of the simulated annealing algorithm. */
typedef struct {
    char *chars;
    size_t char_count;
    float diff;
} Solution;

/* Represent the simulated annealing algorithm state. */
struct saState {
    float temp;
    long long generation;
} state;

/* =========================== Memory management ============================ */

/* Wrapper to standard C malloc() function.
 * Allocate 'size' bytes and return a pointer to the allocated memory.
 * Also checks for allocation failures. */
void *xmalloc(size_t size) {
    void *ptr = malloc(size);
    if (ptr == NULL) {
        fprintf(stderr, "Out of memory allocating %zu bytes\n", size);
        exit(1);
    }
    return ptr;
}

/* Wrapper to standard C calloc() function.
 * Allocate memory for an array of 'nmemb' elements of 'size' bytes each and
 * return a pointer to the allocated memory. The memory is set to zero.
 * Also checks for allocation failures. */
void *xcalloc(size_t nmemb, size_t size) {
    void *ptr = calloc(nmemb, size);
    if (ptr == NULL) {
        fprintf(stderr, "Out of memory allocating %zu bytes\n", nmemb * size);
        exit(1);
    }
    return ptr;
}

/* ============================ Image processing ============================ */

/* Read the image from the 'filename' file with a specific number of channels.
 * The function allocates the pixel buffer loaded from the 'filename' file. 
 * If the requested number of channels is 0 we keep the original channels of
 * the image. Otherwise, we force that number of channels per pixel. 
 * It fills the output image fields with the allocated pixel buffer. It's up to
 * the caller to free this memory. 
 * Return 0 if read successful, return 1 otherwise. */
int readImage(const char *filename, int req_ch, Image* img) {
    int w, h, ch;
    unsigned char *data = stbi_load(filename, &w, &h, &ch, req_ch);
    if (data == NULL) {
        fprintf(stderr, "Error during loading image %s: %s\n", filename, 
                stbi_failure_reason());
        return 1;
    }

    img->pixels = data;
    img->w = w;
    img->h = h;
    img->ch = (req_ch == STBI_ORIG_CHANNELS) ? ch : req_ch;

    return 0;
}

/* Convert the source image to grayscale and store in destination.
 * The function manages all types of channels to convert the input image to its
 * corresponding grayscale image.
 * It assumes that the data and grayscale buffers are pre-allocated and have
 * the same sizes. */
void toGrayscale(Image *src, Image *dst) {
    if (src->w != dst->w || src->h != dst->h) {
        fprintf(stderr, "toGrayscale: source (%dx%d) and destination (%dx%d) "
                "dimensions mismatch\n", src->w, src->h, dst->w, dst->h);
        exit(1);
    }

    for (int i = 0; i < src->w * src->h; i++) {
        unsigned char r, g, b;

        if (src->ch >= RGB_CHANNELS) {
            r = src->pixels[i*src->ch + 0];
            g = src->pixels[i*src->ch + 1];
            b = src->pixels[i*src->ch + 2];
        } else {
            r = g = b = src->pixels[i*src->ch + 0];
        }

        // Use the luminosity formula: 0.299*R + 0.587*G + 0.114*B.
        dst->pixels[i] = (unsigned char)(0.299*r + 0.587*g + 0.114*b);
    }

    dst->ch = GRAY_CHANNELS;
}

/* Detect edges using Sobel operator and store the result in the 'edges'
 * buffer. All the edges with magnitude lower than the threshold value will be
 * discarded. 
 * It assumes that the image pixel buffer and the data buffer have the same
 * sizes. */
void sobelEdgeDetection(Image *img, float threshold, float *edges) {
    // Horizontal gradient kernel.
    static int gx_ker[3][3] = {
        {-1, 0, 1},
        {-2, 0, 2},
        {-1, 0, 1}
    };

    // Vertical gradient kernel.
    static int gy_ker[3][3] = {
        {-1, -2, -1},
        { 0,  0,  0},
        { 1,  2,  1}
    };

    float max_mag = 0.0f;

    // Apply Sobel operator to each pixel. 
    for (int y = 0; y < img->h; y++) {
        for (int x = 0; x < img->w; x++) {

            int gx = 0, gy = 0;
            for (int ky = -1; ky <= 1; ky++) {
                for (int kx = -1; kx <= 1; kx++) {
                    int in_img = (0 <= x+kx && x+kx < img->w && 
                                  0 <= y+ky && y+ky < img->h);
                    unsigned char pixel = in_img ? 
                        IMAGE_AT(img, x + kx, y + ky) : 0;

                    gx += pixel * gx_ker[ky + 1][kx + 1];
                    gy += pixel * gy_ker[ky + 1][kx + 1];
                }
            }

            // Compute gradient magnitude.
            float mag = sqrtf((float)(gx*gx + gy*gy));
            edges[COORD_TO_INDEX(x, y, img->w)] = mag;

            if (mag > max_mag) max_mag = mag;
        }
    }

    // Normalize magnitudes and apply threshold.
    if (max_mag > 0.0f) {
        for (int i = 0; i < img->w * img->h; i++) {
            float mag = edges[i] / max_mag;
            if (mag < threshold) mag = 0.0f;
            edges[i] = mag;
        }
    } 
}

/* Extract a block from the source image. 
 * The function saves the source image block starting at x,y (top-left corner)
 * in the output block image. Out-of-bounds data are treated as 0. 
 * It assumes that the source and block image have the same number of channels.
 * */
void extractImageBlock(Image *img, int x, int y, Image *block) {
    if (img->ch != block->ch) {
        fprintf(stderr, "extractImageBlock: source %d and destination %d "
                "channel mismatch\n", img->ch, block->ch);
        exit(1);
    }

    for (int by = 0; by < block->h; by++) {
        for (int bx = 0; bx < block->w; bx++) {
            int dst_idx = COORD_TO_INDEX(bx, by, block->w) * block->ch;

            if (x + bx >= 0 && x + bx < img->w &&
                y + by >= 0 && y + by < img->h) {
                int src_idx = COORD_TO_INDEX(x+bx, y+by, img->w) * img->ch;

                for (int c = 0; c < img->ch; c++) {
                    block->pixels[dst_idx + c] = img->pixels[src_idx + c];
                }
            } else {
                for (int c = 0; c < img->ch; c++) {
                    block->pixels[dst_idx + c] = 0;
                }
            }
        }
    }
}

#ifdef MINART_DEBUG
/* Save the image as a .png in 'filename'. 
 * Return 0 if successful, return 1 otherwise. */
int writePNGImage(const char *filename, Image *img) {
    if (!stbi_write_png(filename, img->w, img->h, img->ch, img->pixels,
                img->w * img->ch)) {
        fprintf(stderr, "Error writing image: %s\n", filename);
        return 1;
    }

    printf("Written image %s\n", filename);
    return 0;
}
#endif

#ifdef MINART_DEBUG
/* Save the bw x bh image block starting at x,y as a .png in 'filename'. */
int writePNGImageBlock(const char *filename, Image *img, 
                       int x, int y, int bw, int bh) 
{
    if (bw > img->w || bh > img->h) {
        fprintf(stderr, "writePNGImageBlock: image block (%dx%d) is bigger "
                "than (%dx%d) source image\n", bw, bh, img->w, img->h);
        exit(1);
    }

    unsigned char *block_pixels = xmalloc(bw * bh * img->ch *
            sizeof(*block_pixels));

    Image block = {
        .w = bw,
        .h = bh,
        .ch = img->ch,
        .pixels = block_pixels,
    };

    extractImageBlock(img, x, y, &block);

    int ret = writePNGImage(filename, &block);
    free(block_pixels);
    return ret;
}
#endif

/* ============================ Matrix functions ============================ */

/* Normalize the matrix values to [0, 1]. Normalization is skipped if the
 * maximum value is below 'threshold'.
 * Return 0 if normalized, return 1 if skipped. */
int normalizeMatrix(Matrix *mat, float threshold) {
    float max = 0.0f;
    for (int i = 0; i < mat->w * mat->h; i++) {
        if (mat->data[i] > max) max = mat->data[i];
    }

    if (max <= threshold) return 1;

    float scale = 1.0f / max;
    for (int i = 0; i < mat->w * mat->h; i++) {
        mat->data[i] *= scale;
    }

    return 0;
}

/* Scale the source matrix to the destination matrix.
 * It scales the source data buffer to reach the destination sizes and saves it
 * in the pre-allocated destination matrix. 
 * It adapts the algorithm based on the scaling factor:
 * - Upscaling: Uses Bilinear Interpolation to preserve line smoothness.
 * - Downscaling: Uses Strict Max Pooling (Binning) to preserve edge intensity 
 *   without smearing/thickening. */
void scaleMatrix(Matrix *src, Matrix *dst) {
    float scale_x = src->w / (float)dst->w;
    float scale_y = src->h / (float)dst->h;

    // Bilinear Interpolation (Upscaling).
    if (scale_x < 1.0f && scale_y < 1.0f) {
        for (int oy = 0; oy < dst->h; oy++) {
            for (int ox = 0; ox < dst->w; ox++) {
                // Calculate geometric center in source space.
                float gx = (ox + 0.5f) * scale_x - 0.5f;
                float gy = (oy + 0.5f) * scale_y - 0.5f;

                int gxi = (int)floorf(gx);
                int gyi = (int)floorf(gy);

                // Calculate interpolation weights.
                float tx = gx - gxi;
                float ty = gy - gyi;

                // Clamp coordinates.
                int x0 = (gxi < 0) ? 0 : (gxi >= src->w ? src->w - 1 : gxi);
                int y0 = (gyi < 0) ? 0 : (gyi >= src->h ? src->h - 1 : gyi);
                int x1 = (gxi + 1 >= src->w) ? src->w - 1 : gxi + 1;
                int y1 = (gyi + 1 >= src->h) ? src->h - 1 : gyi + 1;

                // Sample 4 neighbors.
                float c00 = MATRIX_AT(src, x0, y0);
                float c10 = MATRIX_AT(src, x1, y0);
                float c01 = MATRIX_AT(src, x0, y1);
                float c11 = MATRIX_AT(src, x1, y1);

                // Bilinear mix.
                float top = c00 * (1.0f - tx) + c10 * tx;
                float bot = c01 * (1.0f - tx) + c11 * tx;
                float val = top * (1.0f - ty) + bot * ty;

                MATRIX_AT(dst, ox, oy) = val;
            }
        }
    } 
    // Strict Max Pooling.
    else {
        for (int oy = 0; oy < dst->h; oy++) {
            // Strict rounded boundaries avoid overlapping bins.
            int isy = (int)(oy * scale_y + 0.5f);
            int iey = (int)((oy + 1) * scale_y + 0.5f);
            
            if (isy < 0) isy = 0;
            if (iey > src->h) iey = src->h;
            // Fallback for very small scales/rounding errors.
            if (isy >= iey) iey = isy + 1; 

            for (int ox = 0; ox < dst->w; ox++) {
                int isx = (int)(ox * scale_x + 0.5f);
                int iex = (int)((ox + 1) * scale_x + 0.5f);

                if (isx < 0) isx = 0;
                if (iex > src->w) iex = src->w;
                if (isx >= iex) iex = isx + 1;

                float max_val = 0.0f;

                for (int y = isy; y < iey; y++) {
                    for (int x = isx; x < iex; x++) {
                        float val = MATRIX_AT(src, x, y);
                        if (val > max_val) max_val = val;
                    }
                }

                MATRIX_AT(dst, ox, oy) = max_val;
            }
        }
    }
}

/* Extract a block from the source matrix. 
 * The function saves the source matrix block starting at x,y (top-left corner)
 * in the output block matrix.
 * Out-of-bounds data are treated as 0. */
void extractMatrixBlock(Matrix *mat, int x, int y, Matrix *block) {
    for (int by = 0; by < block->h; by++) {
        for (int bx = 0; bx < block->w; bx++) {
            if (x + bx >= 0 && x + bx < mat->w && 
                y + by >= 0 && y + by < mat->h)
                MATRIX_AT(block, bx, by) = MATRIX_AT(mat, x+bx, y+by);
            else
                MATRIX_AT(block, bx, by) = 0.0f;
        }
    }
}

#ifdef MINART_DEBUG
/* Convert the source matrix values [0,1] to grayscale pixels [0,255].
 * The function fills the pixel buffer converting the source matrix data to
 * grayscale pixels. It assumes that the matrix and pixel buffers have the same
 * sizes. */
void matrix2Grayscale(Matrix *mat, unsigned char *data) {
    for (int i = 0; i < mat->w * mat->h; i++) {
        data[i] = (unsigned char)(mat->data[i] * 255.0f);
    }
}
#endif

#ifdef MINART_DEBUG
/* Save the matrix as a .png in 'filename'.
 * Return 0 if successful, return 1 otherwise. */
int writePNGMatrix(const char *filename, Matrix *mat) {
    unsigned char *pixels = xmalloc(mat->w * mat->h * sizeof(*pixels));
    matrix2Grayscale(mat, pixels);

    Image img = {
        .w = mat->w,
        .h = mat->h,
        .ch = GRAY_CHANNELS,
        .pixels = pixels,
    };

    if (writePNGImage(filename, &img) != 0) {
        free(img.pixels);
        return 1;
    }

    free(img.pixels);
    return 0;
}
#endif

#ifdef MINART_DEBUG
/* Save the bw x bh matrix block starting at x,y as a .png in 'filename'. */
int writePNGMatrixBlock(const char *filename, Matrix *mat, 
                        int x, int y, int bw, int bh) 
{
    float *block_data = xmalloc(bw * bh * sizeof(*block_data));
    Matrix block = {
        .w = bw,
        .h = bh,
        .data = block_data,
    };

    extractMatrixBlock(mat, x, y, &block);
    if (writePNGMatrix(filename, &block) != 0) {
        free(block_data);
        return 1;
    }

    free(block_data);
    return 0;
}
#endif

/* ================================== Font ================================== */

/* Allocate the buffer that contains the bytes read from the 'filename' file.
 * It's up to the caller to free this memory. 
 * Return the allocated buffer if successful, return NULL otherwise. */
char *readFile(const char *filename) {
    FILE *fp = fopen(filename, "rb");
    if (fp == NULL) {
        fprintf(stderr, "Error opening file %s: %s\n", 
                filename, strerror(errno));
        return NULL;
    }
    
    fseek(fp, 0, SEEK_END);
    long fsize = ftell(fp);
    if (fsize < 0) {
        fprintf(stderr, "Error getting file size\n");
        fclose(fp);
        return NULL;
    }
    fseek(fp, 0, SEEK_SET);
    
    char *fbuf = xmalloc(fsize * sizeof(*fbuf));
    size_t bytes_read = fread(fbuf, 1, fsize, fp);
    if (bytes_read != (size_t)fsize) {
        fprintf(stderr, "Error reading file %s: expected %ld bytes, read "
                "%zu\n", filename, fsize, bytes_read);
        free(fbuf);
        fclose(fp);
        return NULL;
    }

    fclose(fp);
    return fbuf;
}

/* Generate a reference atlas of bitmaps for printable ASCII characters. 
 * The function loads a TrueType font and rasterizes the printable ASCII
 * characters into a grid of bitmaps. Each character is centered within a
 * font_w x font_h size block.
 * Return the array of characters bitmaps if successful, return NULL otherwise.
 * */
unsigned char **generateReferenceAtlas(const char *font_file, int font_h) {
    int font_w = (int)(font_h / FONT_ASPECT_RATIO);

    // Load the font file into buffer.
    unsigned char *font_buf = (unsigned char *)readFile(font_file);
    if (font_buf == NULL) return NULL;

    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, font_buf, 0)) {
        free(font_buf);
        return NULL;
    }

    float scale = stbtt_ScaleForPixelHeight(&info, font_h);

    // Get vertical metrics to determine the baseline position.
    int ascent, descent, lineGap;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);
    int baseline = (int)(ascent * scale);
    
    size_t size = LAST_CHAR_CODE - FIRST_CHAR_CODE + 1;
    unsigned char **atlas = xcalloc(size, sizeof(*atlas));

    for (int c = FIRST_CHAR_CODE; c <= LAST_CHAR_CODE; c++) {
        int w, h, xoff, yoff;
        int index = GET_CHAR_INDEX(c);

        atlas[index] = xcalloc(font_w * font_h, sizeof(**atlas));

        // Get horizontal metrics to center the character horizontally.
        int advanceWidth, leftSideBearing;
        stbtt_GetCodepointHMetrics(&info, c, &advanceWidth, &leftSideBearing);

        // Get the bitmap of the character.
        unsigned char* temp_bitmap = stbtt_GetCodepointBitmap(
            &info, scale, scale, c, &w, &h, &xoff, &yoff
        );
        if (temp_bitmap == NULL) continue;

        // Horizontal positioning. We center the character slot within our
        // block and then we add 'xoff' to position the ink correctly.
        int char_width_pixels = (int)(advanceWidth * scale);
        int start_x = ((font_w - char_width_pixels) / 2) + xoff;

        // Vertical positioning. We start at the baseline and add 'yoff'.
        int start_y = baseline + yoff;

        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                if (start_x + x >= 0 && start_x + x < font_w &&
                    start_y + y >= 0 && start_y + y < font_h) {

                    int src_idx = y * w + x;
                    int dst_idx = (start_y + y) * font_w + (start_x + x);

                    atlas[index][dst_idx] = temp_bitmap[src_idx];
                }
            }
        }
        stbtt_FreeBitmap(temp_bitmap, NULL);
    }

    free(font_buf);
    
    return atlas;
}

/* Free the allocated memory for the font atlas. */
void freeAtlas(unsigned char **atlas) {
    if (atlas == NULL) return;

    size_t size = LAST_CHAR_CODE - FIRST_CHAR_CODE + 1;
    for (size_t i = 0; i < size; i++) free(atlas[i]);
    free(atlas);
}

/* ================================= Cache ================================== */
/* The following functions create and manage the cache used by the program. 
 * They divide the source image into block_w x block_h blocks.
 * stride_bx and stride_by are the distances between consecutive block origins.
 * They are <= block_w and block_h so that the blocks evenly span the full
 * matrix and adjacent blocks may overlap by a few pixels. */

/* Initialize and fill the color cache.
 * The allocated color cache is a sequence of colors computed as the average
 * color for each and individual image block. It's up to the caller to free
 * this memory. */
Color *initColorCache(Image *img, int block_w, int block_h, 
                      float stride_bx, float stride_by, 
                      int cols, int rows) 
{
    Color *colors = xmalloc(cols * rows * sizeof(*colors));

    unsigned char *block_pixels = xmalloc(block_w * block_h * img->ch *
            sizeof(*block_pixels));
    Image block = {
        .w = block_w,
        .h = block_h,
        .ch = img->ch,
        .pixels = block_pixels,
    };

    // Loop on the image blocks.
    for (int y = 0; y < rows; y++) {
        for (int x = 0; x < cols; x++) {
            float bx = x * stride_bx;
            float by = y * stride_by;

            // Handle blocks that overflow the target image.
            if (bx + block_w > img->w) bx = (float)(img->w - block_w);
            if (by + block_h > img->h) by = (float)(img->h - block_h);

            extractImageBlock(img, (int)bx, (int)by, &block);

            // Compute the average color.
            int sum_r = 0, sum_g = 0, sum_b = 0;
            int pixel_count = block.w * block.h;
            for (int i = 0; i < pixel_count; i++) {
                int idx = i * block.ch;

                if (block.ch >= RGB_CHANNELS) {
                    sum_r += block.pixels[idx + 0];
                    sum_g += block.pixels[idx + 1];
                    sum_b += block.pixels[idx + 2];
                } else {
                    sum_r += block.pixels[idx];
                    sum_g += block.pixels[idx];
                    sum_b += block.pixels[idx];
                }
            }

            int idx = COORD_TO_INDEX(x, y, cols);
            if (pixel_count > 0) {
                colors[idx].r = (unsigned char)(sum_r / pixel_count);
                colors[idx].g = (unsigned char)(sum_g / pixel_count);
                colors[idx].b = (unsigned char)(sum_b / pixel_count);
            } else {
                colors[idx] = (Color){0, 0, 0};
            }
        }
    }

    free(block.pixels);
    return colors;
}

/* Initialize and fill the block cache.
 * The allocated block cache is a sequence of scaled blocks. So the resulting
 * dimension is [cols * rows]. It's up to the caller to free this memory. */
BlockCache initBlockCache(Matrix *mat, int block_w, int block_h,  
                   float stride_bx, float stride_by, 
                   int target_w, int target_h, int cols, int rows)
{
    if (cols <= 0 || rows <= 0 || block_w <= 0 || block_h <= 0 || target_w <= 0
        || target_h <= 0) {
        fprintf(stderr, "initBlockCache: invalid dimensions\n");
        exit(1);
    }

    BlockCache cache;
    cache.block_count = cols * rows;
    cache.blocks = xmalloc(cache.block_count * sizeof(*cache.blocks));

    for (size_t i = 0; i < cache.block_count; i++) {
        cache.blocks[i] = xmalloc(target_w * target_h *
                sizeof(**cache.blocks));
    }

    float *block_data = xmalloc(block_w * block_h * sizeof(*block_data));
    Matrix block = {
        .w = block_w,
        .h = block_h,
        .data = block_data,
    };

    float *scaled_data = xmalloc(target_w * target_h * sizeof(*scaled_data));
    Matrix scaled = {
        .w = target_w,
        .h = target_h,
        .data = scaled_data,
    };

    // Loop on the matrix blocks.
    for (int y = 0; y < rows; y++) {
        for (int x = 0; x < cols; x++) {
            float bx = x * stride_bx;
            float by = y * stride_by;

            // Handle blocks that overflow the target image.
            if (bx + block_w > mat->w) bx = (float)(mat->w - block_w);
            if (by + block_h > mat->h) by = (float)(mat->h - block_h);

            extractMatrixBlock(mat, (int)bx, (int)by, &block);

            // Scale the block to fit target size.
            scaleMatrix(&block, &scaled);

            // Normalize the scaled block pixels.
            if (normalizeMatrix(&scaled, 0.05f) != 0) {
                memset(scaled.data, 0, scaled.w * scaled.h *
                        sizeof(*scaled.data));
            }

            int block_index = COORD_TO_INDEX(x, y, cols);
            memcpy(cache.blocks[block_index], scaled.data, scaled.w * scaled.h
                    * sizeof(*scaled.data));
        }
    }

    free(block.data);
    free(scaled.data);
    return cache;
}

/* Free the memory allocated for the block cache. */
void freeBlockCache(BlockCache *cache) {
    if (cache == NULL) return;

    for (size_t i = 0; i < cache->block_count; i++) {
        free(cache->blocks[i]);
    }
    free(cache->blocks);
}

/* ========================== Simulated annealing =========================== */

/* Compute the difference between matrix data buffer and pixel buffer as the
 * mean absolute difference between their values. It assumes that the two
 * buffers have the same size. 
 * The final difference is the sum of the differences between their values at
 * the same col,row position. 
 * Returns a value in [0-1], where 0 means a perfect match and 1 means the
 * maximum possible difference. */
float computeBlockDiff(float *data, unsigned char *pixels, int w, int h) {
    float diff = 0.0f;
    int pixel_count = w*h;

    for (int i = 0; i < pixel_count; i++) {
        float val = data[i];
        float pix = pixels[i] / 255.0f;
        diff += fabsf(val - pix);
    }

    if (pixel_count > 0) return diff / (float)pixel_count;
    return 1.0f;
}

/* Apply 'count' mutations to the solution and save the mutated character
 * indices in the preallocated 'indices' array.
 * Characters are sampled based on their structure and shading. */ 
void mutateSolution(Solution *sol, int count, int *indices) {
    static const char g_struct[] = "|/\\-_()[]{}<>=+";
    static const int g_struct_len = sizeof(g_struct) - 1;

    static const char g_shade[] = "@#%&$WMB8.,:;'\"`~^";
    static const int g_shade_len = sizeof(g_shade) - 1;

    for (int m = 0; m < count; m++) {
        int i = RAND_IN_RANGE(0, sol->char_count - 1);
        indices[m] = i;

        int r = rand() % 100;

        // Mutate the character. 
        if (r < 15) {        // 15% blank
            sol->chars[i] = ' ';
        } else if (r < 55) { // 40% structural
            sol->chars[i] = g_struct[rand() % g_struct_len];
        } else if (r < 80) { // 25% shading
            sol->chars[i] = g_shade[rand() % g_shade_len];
        } else {             // 20% any character
            sol->chars[i] = RAND_IN_RANGE(FIRST_CHAR_CODE, LAST_CHAR_CODE);
        }
    }
}

/* Print the wxh characters of the solution on the screen along with stats.
 * It fills the provided pre-allocated buffer of size 'size' for performance
 * reasons.
 * The functions uses the VT100 escape sequences and ANSI true color. */
void showSolution(Solution *sol, Color *colors, int w, int h, 
                  char *buf, size_t bufsize, const char *stats) 
{
    char *p = buf;
    char *end = buf + bufsize - 1;
 
    p += snprintf(p, end-p, "\x1b[H\x1b[2J\x1b[3J"); // Clear the screen.

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int idx = COORD_TO_INDEX(x, y, w);

            if (colors) {
                p += snprintf(p, end-p, "\x1b[38;2;%d;%d;%dm",
                       colors[idx].r,
                       colors[idx].g,
                       colors[idx].b);
            }

            if (p < end) *p++ = sol->chars[idx];
        }

        if (p < end) *p++ = '\n';
    }
 
    if (colors) p += snprintf(p, end-p, "\x1b[0m"); // Reset colors
    if (p < end) *p++ = '\n';

    if (stats) p += snprintf(p, end-p, "%s", stats);

    fwrite(buf, 1, p-buf, stdout);
    fflush(stdout);
}

/* ======================== Store/Retrieve solution ========================= */

/* Save a binary representation of the solution and program state. 
 * Return 0 if successful, return 1 otherwise. */
int saveBinary(const char *filename, Solution *sol) {
    FILE *fp = fopen(filename, "wb");
    if (fp == NULL) {
        fprintf(stderr, "Error opening binary file %s: %s\n", 
                filename, strerror(errno));
        return 1;
    }

    if (fwrite(&state, sizeof(state), 1, fp) != 1) goto saveerr;
    if (fwrite(sol, sizeof(*sol), 1, fp) != 1) goto saveerr;
    if (fwrite(sol->chars, sizeof(*sol->chars)*sol->char_count, 1, fp) != 1)
        goto saveerr;

    fclose(fp);
    return 0;

saveerr:
    fprintf(stderr, "Error writing binary file: %s\n", filename);
    fclose(fp);
    return 1;
}

/* Load a binary representation of the solution and program state.
 * Return 0 if successful, return 1 otherwise. */
int loadBinary(const char *filename, Solution *sol) {
    FILE *fp = fopen(filename, "rb");
    if (fp == NULL) {
        fprintf(stderr, "Error opening binary file %s: %s\n", 
                filename, strerror(errno));
        return 1;
    }

    if (fread(&state, sizeof(state), 1, fp) != 1) goto loaderr;
    free(sol->chars);
    if (fread(sol, sizeof(*sol), 1, fp) != 1) goto loaderr;
    sol->chars = xmalloc(sol->char_count * sizeof(*sol->chars));
    if (fread(sol->chars, sizeof(*sol->chars)*sol->char_count, 1, fp) != 1)
        goto loaderr;

    fclose(fp);
    return 0;

loaderr:
    fprintf(stderr, "Error loading binary file: %s\n", filename);
    fclose(fp);
    return 1;
}

/* Write the wxh characters of the solution into 'filename'.
 * Return 0 if successful, return 1 otherwise. */
int writeSolution(const char *filename, Solution *sol, int w, int h) {
    FILE *fp = fopen(filename, "w");
    if (fp == NULL) {
        fprintf(stderr, "Error opening file %s: %s\n", 
                filename, strerror(errno));
        return 1;
    }

    for (int y = 0; y < h; y++) {
        fwrite(&sol->chars[y*w], sizeof(*sol->chars), w, fp);
        fwrite("\n", sizeof(char), 1, fp);
    }

    fclose(fp);
    return 0;
}

/* ====================== Low level terminal handling ======================= */

/* Restore the terminal to its original settings. */
void disableRawMode(void) {
    printf("\x1b[0m"); // Set default colors
    printf("\x1b[?25h"); // Show cursor

    // Restore the original terminal attributes.
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_termios);
    // Restore blocking mode for the file descriptor.
    int flags = fcntl(STDIN_FILENO, F_GETFL);
    fcntl(STDIN_FILENO, F_SETFL, flags & ~O_NONBLOCK);
}

/* Configure the terminal for non-blocking, unbuffered input. */
void enableRawMode(void) {
    // Save the current terminal attributes.
    tcgetattr(STDIN_FILENO, &orig_termios);

    // Restore terminal settings on normal exit.
    atexit(disableRawMode);

    struct termios raw = orig_termios;

    // Disable canonical mode to read byte-by-byte.
    // Disable ECHO so doesn't print to the screen.
    // Disable Ctrl-C signal.
    raw.c_lflag &= ~(ICANON | ECHO | ISIG);
    raw.c_iflag &= ~(IXON); // Disable Ctrl-S/Ctrl-Q.

    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);

    // Set the file descriptor to non-blocking.
    int flags = fcntl(STDIN_FILENO, F_GETFL);
    fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
}

/* ================================== Main ================================== */

/* Show how to use this program. */
void showHelp(const char *progname) {
    fprintf(stderr, "Usage: %s <image> <filename.bin> [options]\n"
        "\n"
        "   --width     <int>       Set the number of horizontal characters.\n"
        "   --height    <int>       Set the number of vertical characters.\n"
        "                           (Ignored if width is set).\n"
        "   --scale     <float>     Scale factor (0.0 - 1.0). Default: 0.5.\n"
        "                           (Ignored if width or height is set).\n"
        "   --output    <filename>  File path to write the generated ASCII art.\n"
        "   --font      <filename>  File path to a TrueType font file.\n"
        "                           Default: fonts/inconsolata.ttf\n"
        "   --sleep     <us>        Microseconds to sleep between updates. Default: 0.\n"
        "   --color                 Show colors.\n"
        "   --restart               Start a fresh run, ignoring any saved state.\n"
        "   --help                  Just show this help.\n"
        "\n"
        "   Press q to stop the simulation.\n"
        "\n",
        progname);
}

int main(int argc, char **argv) {
    Image img, gray;
    Matrix edges;
    unsigned char **atlas;

    if (argc < 3) {
        showHelp(argv[0]);
        exit(1);
    }

    if (readImage(argv[1], STBI_ORIG_CHANNELS, &img) != 0) exit(1);

    for (int j = 3; j < argc; j++) {
        int moreargs = j+1 < argc;

        if (strcmp(argv[j], "--width") == 0 && moreargs) {
            opt_width = atoi(argv[++j]);
            if (opt_width < 0)       opt_width = 1;
            if (opt_width > img.w) opt_width = img.w;
        } else if (strcmp(argv[j], "--height") == 0 && moreargs) {
            opt_height = atoi(argv[++j]);
            if (opt_height < 0)       opt_height = 1;
            if (opt_height > img.h) opt_height = img.h;
        } else if (strcmp(argv[j], "--scale") == 0 && moreargs) {
            opt_scale = atof(argv[++j]);
            if (opt_scale <= 0.0f) opt_scale = 0.01f;
            if (opt_scale > 1.0f) opt_scale = 1.0f;
        } else if (strcmp(argv[j], "--color") == 0) {
            opt_color = 1;
        } else if (strcmp(argv[j], "--output") == 0 && moreargs) {
            opt_output = argv[++j];
        } else if (strcmp(argv[j], "--font") == 0 && moreargs) {
            opt_font = argv[++j];
        } else if (strcmp(argv[j], "--sleep") == 0 && moreargs) {
            opt_sleep = atoi(argv[++j]);
            if (opt_sleep < 0) opt_sleep = 0;
        } else if (strcmp(argv[j], "--restart") == 0) {
            opt_restart = 1;
        } else if (strcmp(argv[j], "--help") == 0) {
            showHelp(argv[0]);
            exit(0);
        } else {
            fprintf(stderr, "%s: unrecognized option '%s'\n", 
                    argv[0], argv[j]);
            fprintf(stderr, "Try '%s --help' for more information.\n",
                    argv[0]);
            exit(1);
        }
    }

    unsigned char *gray_pixels = xmalloc(img.w * img.h * sizeof(*gray_pixels));
    gray = (Image){
        .w = img.w,
        .h = img.h,
        .ch = GRAY_CHANNELS,
        .pixels = gray_pixels,
    };
    toGrayscale(&img, &gray);

    float *edges_data = xmalloc(gray.w * gray.h * sizeof(*edges_data));
    edges = (Matrix){
        .w = gray.w,
        .h = gray.h,
        .data = edges_data,
    };

    sobelEdgeDetection(&gray, 0.1f, edges.data);

    if ((atlas = generateReferenceAtlas(opt_font, FONT_HEIGHT)) == NULL)
        exit(1);

    /* Compute grid dimensions based on user input. */
    int target_cols, target_rows;
    int use_scale = opt_width <= 0 && opt_height <= 0;
    
    if (use_scale) {
        target_cols = (int)(edges.w * opt_scale);
        target_rows = (int)(((float)edges.h * target_cols) / ((float)edges.w *
                    FONT_ASPECT_RATIO));
    } else if (opt_width > 0) {
        target_cols = opt_width;
        target_rows = (int)(((float)edges.h * target_cols) / ((float)edges.w *
                    FONT_ASPECT_RATIO));
    } else {
        target_rows = opt_height;
        target_cols = (int)(((float)edges.w * target_rows * FONT_ASPECT_RATIO)
                / (float)edges.h);
    }

    if (target_cols < 1) target_cols = 1;
    if (target_rows < 1) target_rows = 1;

    // Round up to ensure the blocks always cover the full image.
    int block_w = ceil((float)edges.w / target_cols);
    int block_h = ceil((float)edges.h / target_rows);

    if (block_w < 1) block_w = 1;
    if (block_w > edges.w) block_w = edges.w;
    if (block_h < 1) block_h = 1;
    if (block_h > edges.h) block_h = edges.h;

    size_t nchars = target_cols * target_rows;

    float stride_bx = (target_cols > 1) ?
        (float)(edges.w - block_w) / (target_cols - 1) : 0.0f;
    float stride_by = (target_rows > 1) ?
        (float)(edges.h - block_h) / (target_rows - 1) : 0.0f;

    // Pre-calculate the scaling and coloring for every block.
    printf("Pre-computing image scaling ");
    if (opt_color) printf("and coloring ");
    printf("(this may take a moment)...\n");

    BlockCache cache = initBlockCache(&edges, block_w, block_h, stride_bx,
            stride_by, FONT_WIDTH, FONT_HEIGHT, target_cols, target_rows);

    Color *colors = NULL;
    if (opt_color) colors = initColorCache(&img, block_w, block_h, stride_bx,
            stride_by, target_cols, target_rows);

    /* Initialize the simulated annealing algorithm. */ 
    srand(time(NULL));

    int max_mutations = (int)(nchars * 0.01f); // 1% of the total characters.
    if (max_mutations < 5) max_mutations = 5;

    long long max_gen = 250000;
    float start_temp  = 0.1f;
    float end_temp    = 0.0001f;
    float cooling_phase_ratio = 1.0f; // We want to reach end_temp after 100% 
                                      // of max generations. The rest are
                                      // greedy optimizations.
    long long cooling_steps = (long long)(max_gen * cooling_phase_ratio);
    float cooling_rate = powf(end_temp / start_temp, 1.0f / cooling_steps);

    Solution best = {
        .chars = xmalloc(nchars * sizeof(*best.chars)),
        .char_count = nchars,
    };
    Solution absbest = {
        .chars = xmalloc(nchars * sizeof(*absbest.chars)),
        .char_count = nchars,
    };
    Solution curr = {
        .chars = xmalloc(nchars * sizeof(*curr.chars)),
        .char_count = nchars,
    };

    int new_run = 1;

    if (!opt_restart) {
        if (loadBinary(argv[2], &best) == 0) {
            if (best.char_count == nchars) {
                // The user did not change the size since the last run.
                new_run = 0;
            } else {
                // The loaded buffer is the wrong size.
                free(best.chars);
                best.chars = xmalloc(nchars * sizeof(*best.chars));
                best.char_count = nchars;
            }
        }
    }

    if (new_run) {
        for (size_t i = 0; i < nchars; i++) {
            best.chars[i] = RAND_IN_RANGE(FIRST_CHAR_CODE, LAST_CHAR_CODE);
        }

        best.diff = 0.0f;
        for (size_t i = 0; i < nchars; i++) {
            float *block_data = cache.blocks[i];

            best.diff += computeBlockDiff(block_data,
                    atlas[GET_CHAR_INDEX(best.chars[i])], FONT_WIDTH,
                    FONT_HEIGHT);
        }

        state.generation = 0;
        state.temp = start_temp;
    }

    memcpy(absbest.chars, best.chars, nchars);
    absbest.diff = best.diff;

    
    size_t bufsize = (target_cols * target_rows * 25) + // w * h * color codes
                     (target_rows * 2) + 256;           // new lines + stats 
    char *frame_buf = xmalloc(bufsize * sizeof(*frame_buf));

    char stats_buf[256];

    printf("\x1b[?25l"); // Hide cursor
    enableRawMode();

    int *changed_indices = xmalloc(nchars * sizeof(*changed_indices));
    long long *last_modified = xmalloc(nchars * sizeof(*last_modified));
    for (size_t i = 0; i < nchars; i++) last_modified[i] = -1;
 
    /* Evolve the current solution using simulated annealing. */
    while(1) {
        char c;
        if (read(STDIN_FILENO, &c, 1) == 1) {
            if (c == 'q' || c == 'Q' || c == '\x03') goto end_simulation;
        }
                
        // Copy the best solution and mutate it.
        memcpy(curr.chars, best.chars, nchars);
        curr.diff = best.diff;

        // Linearly decrease the mutations as we progress.
        float progress = (float)state.generation / cooling_steps;
        if (progress > 1.0f) progress = 1.0f;

        int curr_mutations = max_mutations - (int)((max_mutations-1) *
                progress);
        if (curr_mutations < 5) curr_mutations = 5;
        
        int mutation_count = RAND_IN_RANGE(1, curr_mutations);
        mutateSolution(&curr, mutation_count, changed_indices);

        // Compute the differences between the image edge blocks and the
        // corresponding character bitmaps of the mutated solution.
        for (int k = 0; k < mutation_count; k++) {
            int char_idx = changed_indices[k];

            // Check if it is a duplicate mutation.
            if (last_modified[char_idx] == state.generation) continue;

            last_modified[char_idx] = state.generation;

            float *block_data = cache.blocks[char_idx];
            float old_diff = computeBlockDiff(block_data,
                    atlas[GET_CHAR_INDEX(best.chars[char_idx])],
                    FONT_WIDTH, FONT_HEIGHT);
            float new_diff = computeBlockDiff(block_data,
                    atlas[GET_CHAR_INDEX(curr.chars[char_idx])], 
                    FONT_WIDTH, FONT_HEIGHT);

            curr.diff += new_diff - old_diff;
        }

        // From time to time recalculate the diff from scratch to avoid
        // floating point drift.
        if ((state.generation % 1000) == 0) {
            curr.diff = 0;
            for (size_t i = 0; i < nchars; i++) {
                float *block_data = cache.blocks[i];
                curr.diff += computeBlockDiff(block_data,
                    atlas[GET_CHAR_INDEX(curr.chars[i])],
                    FONT_WIDTH, FONT_HEIGHT);
            }
        }

        // Accept the mutated solution if better than the best or if the
        // temperature is hot. 
        // In particular, if rand[0, 1] < e^(D/T) where D is the difference
        // between the best and the current energy functions and T is the
        // current temperature then we accept a worse solution too.
        if (curr.diff < best.diff || (state.temp > 0 &&
                    ((float)rand()/RAND_MAX) < expf((best.diff -
                        curr.diff)/state.temp))) {
            memcpy(best.chars, curr.chars, nchars);
            best.diff = curr.diff;

            if (best.diff < absbest.diff) {
                memcpy(absbest.chars, best.chars, nchars);
                absbest.diff = best.diff;
            }

            float percdiff = (best.diff / nchars) * 100.0f;
            snprintf(stats_buf, sizeof(stats_buf),
                    "gen:%lld: diff:%.4f%%, temp:%f\n" 
                    "Press q to quit\n",
                    state.generation, percdiff, state.temp);
            showSolution(&best, colors, target_cols, target_rows, frame_buf,
                    bufsize, stats_buf);
            usleep(opt_sleep);
        }

        // From time to time save the best solution into a binary file.
        if ((state.generation % 1000) == 0) {
            if (saveBinary(argv[2], &absbest) != 0) exit(1);
        }

        // Update the simulated annealing state.
        state.generation++; 
        state.temp *= cooling_rate;
    }

end_simulation:
    printf("\x1b[?25h"); // Show cursor
    disableRawMode();

    printf("\n\n");
    float percdiff = (absbest.diff / nchars) * 100.0f;
    printf("Simulation stopped at gen:%lld: diff:%.4f%%, temp:%f\n",
            state.generation, percdiff, state.temp);
    if (saveBinary(argv[2], &absbest) != 0) exit(1);
    printf("Simulation state saved in %s\n", argv[2]);

    if (opt_output) {
        if (writeSolution(opt_output, &absbest, target_cols, target_rows) == 0)
            printf("ASCII art written in %s\n", opt_output);
    }

    stbi_image_free(img.pixels); free(gray.pixels); free(edges.data);
    freeAtlas(atlas);
    freeBlockCache(&cache);
    free(colors);
    free(best.chars); free(absbest.chars); free(curr.chars);
    free(frame_buf);
    free(changed_indices); free(last_modified);

    return 0;
}

