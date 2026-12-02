### Render a text into a pixel area

This program uses the freetype library and gdcm to render lines of characters in a given font into a series of DICOM images.

![Example](images/example.png)

The output generates two folders with numbered files. One folder (without_text) contains the input images after the random contrast change, the second folder (with_text) contains the same images with random text placed on them. The two images of a pair differ only in the text. The location of each line of text placed on each image is stored in a file called boundingBoxes.json.

In order to control the generation of images a json control file is used. The file mimics some usual placements of text on medical images. This includes text in the 4 corners of the image and some short text in the middle. The file also specifies different fonts that should be used as well as font sizes.

```{json}
{
  "model": "text in medical images",
  "description": "Describe a sequence that will be sufficient to generate an image with burned in information.",
  "logic": {
    "image_contrasts": [
      {
        "name": "bone",
        "min": [
          -0.2,
          0.2
        ],
        "max": [
          0.8,
          1.2
        ]
      }
    ],
    "font": [
      {
        "name": "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "sizes": [
          6,
          8,
          11,
          12,
          15
        ],
        "face_indexes": [
          0
        ]
      },
      {
        "name": "/root/render_char_to_28x28/data/Menlo.ttc",
        "sizes": [
          6,
          8,
          11,
          12,
          15
        ],
        "face_indexes": [
          0
        ]
      }
    ],
    "placement": {
      "top-left": {
        "x": [
          0.01,
          0.02
        ],
        "y": [
          0.01,
          0.02
        ],
        "repeat-spacing": [
          1,
          2
        ],
        "how-many": [
          0,
          6
        ],
        "lengths": [
          2,
          20
        ],
        "types": [
          "Date",
          "Name",
          "SeriesDescription"
        ]
      },
      "top-right": {
        "x": [
          -0.3,
          -0.28
        ],
        "y": [
          0.01,
          0.02
        ],
        "repeat-spacing": [
          1,
          2
        ],
        "how-many": [
          0,
          6
        ],
        "lengths": [
          2,
          20
        ],
        "types": [
          "Date",
          "Name",
          "SeriesDescription"
        ]
      },
      "bottom-left": {
        "x": [
          0.02,
          0.03
        ],
        "y": [
          -0.06,
          -0.04
        ],
        "repeat-spacing": [
          1,
          2
        ],
        "how-many": [
          0,
          6
        ],
        "lengths": [
          2,
          20
        ],
        "types": [
          "Date",
          "Name",
          "SeriesDescription"
        ]
      },
      "bottom-right": {
        "x": [
          -0.3,
          -0.2
        ],
        "y": [
          -0.06,
          -0.04
        ],
        "repeat-spacing": [
          1,
          2
        ],
        "how-many": [
          0,
          6
        ],
        "lengths": [
          2,
          20
        ],
        "types": [
          "Date",
          "Name",
          "SeriesDescription"
        ]
      },
      "somewhere": {
        "x": [
          0.2,
          0.8
        ],
        "y": [
          0.2,
          0.8
        ],
        "repeat-spacing": [
          1,
          2
        ],
        "how-many": [
          1,
          2
        ],
        "lengths": [
          1,
          4
        ],
        "types": [
          "Date",
          "Name",
          "SeriesDescription"
        ]
      }
    },
    "types": [
      {
        "name": "Name",
        "generator": "[A-Z][a-z,_-]+"
      },
      {
        "name": "Date",
        "generator": "[0-9][0-9][-/][0-9][0-9][-/][0-9][0-9][0-9][0-9]"
      },
      {
        "name": "SeriesDescription",
        "generator": "[A-Z][a-z]+[ ,.-]+"
      }
    ]
  }
}
```
### Text layout, text types and multi-line blocks

The text drawing is in `text_scene.h` (the file header describes every option). In addition to the keys above:

- **`logic.font_selection`**: `"image"` (default, one font for the whole image as before), `"placement"` (one font per placement or block) or `"line"` (one font per line).
- **`logic.size_rules`**: `[{"max_side": 192, "sizes": [4, 4.5, 5, 5.5, 6]}, ...]`: images whose longer side is at most `max_side` (first matching rule) take every font size from this list (small images such as 128 × 128 PET carry small but readable text). Bitmap fonts are then only chosen if they have a strike close to the size.
- Lines that would be drawn over text of an earlier placement are left out.
- **`logic.min_contrast`**: if the pen differs from the mean background under the text by less than this fraction of the image range, the pen moves to the other side of the background, so no text is drawn invisibly (default 0).
- **Font entries:** `"bold": true` marks fonts for headings. Bitmap fonts with fixed sizes (`.otb`, `.pcf.gz`, e.g. terminus or the X11 misc-fixed fonts) use the size closest to the requested one.
- **Placements of kind `"lines"`** (the default): lines at an anchor as before. New keys:
  - `align`: `left`, `right`, `center` or `auto`. A list picks one at random. Right corners use `"right"`, so the text ends at the image edge.
  - `transforms`: `none`, `rot90`, `rot180`, `rot270` or `mirror`; vertical text and mirrored lead markers.
  - `tilt`, `tilt-angle`: probability that a line is also rotated by a small angle, the angle range in degrees `[min, max]` (random sign; default `[3, 30]`); slanted initials and lead markers. The ground truth box is the axis-aligned box of the rotated text, the box field `angle` the angle.
  - `scatter`: `true` gives every line its own random position in the `x`/`y` ranges, its own alignment and transform; lines do not overlap text drawn before and stay inside the image (text anywhere in the image, not only at anchors).
  - `antialias`: the probability of anti-aliased text. Otherwise the text is drawn with hard pixel edges, as on many modality consoles.
  - `letter-spacing`: extra space between characters as a fraction of the font size, a number or a range `[min, max]` (a random value for every line). Negative values give tight text, positive values wide text, e.g. `[-0.1, 0.4]`. The space is added between characters only; with very tight values a character still advances by at least one pixel. Without the key, the `--letter_spacing` command line option applies (default 0).
  - `probability` (the chance that a placement is used at all), `colors` (names of the color sets to use) and `sizes`.
- **Placements of kind `"block"`:** rectangles filled with multi-line text, as on report pages, web pages and the panels of analysis software stored as screen captures, or measurement boxes on images.
  - Layouts `paragraph`, `list`, `table` (2–n columns, optional header row and rules between rows) and `labels` (key/value pairs).
  - Optional heading in a larger or bold font, frame, padding, line spacing and `letter-spacing` (one value for the whole block, used for word wrapping too).
  - A block is only placed where it does not cover text drawn before.
- **`types`:** text that looks real instead of random characters.
  - `"generator"`: a pattern or a list of patterns, with `[a-z]` classes, `(a|b)` alternatives, `? * + {n} {n,m}`, `<Type>` references to other types and `\.` literals.
  - `"choices"`: a list of strings.
  - `"corpus"`: a text file. Word sequences follow the word pairs of the file, with `"words": [min, max]`.
  - A placement uses `types` (paragraphs and lists), `key-types`/`value-types` (tables and labels) and `heading-types`. Without types, random characters are drawn as before.

Backgrounds, frames and table rules are drawn into both images of a pair. The text goes only into `with_text`, so the pair differs only in the text. Each text segment (a line or a table cell) is one entry in `boundingBoxes.json`: the box of the pixels that changed, with the text and new fields `placement`, `kind` (`line`, `block_paragraph`, `block_table`, ...), `font`, `font_size`, `letter_spacing`, `transform` and `antialias`. The random contrast change is now chosen for every image, not once per run. Unsigned 16-bit images keep values above 32767.

The RewritePixel evaluation (`RewritePixel/evaluation/make_text_configs.py`) writes three configurations with these options: text on medical images, screen captures of analysis software, and report and web pages.

### Limitations

The input files are assumed to be grayscale 16-bit or 8-bit (DICOM, MONOCHROME2). The output can be either DICOM or png (16-bit, grayscale stored as color). Rotations are multiples of 90 degrees.


## Build the program

The build can be done in a docker container (Debian 13) that contains all the required libraries. It builds the source in this directory, for arm64 and amd64:
```
docker buildx build --platform linux/amd64,linux/arm64 -f build/Dockerfile -t render_char_to_28x28 --load .
```
The executables `renderText`, `png162dcm` and `pngEnhance` are in `/usr/local/bin`. The container includes about 60 fonts: DejaVu, Liberation, FreeFont, croscore (Arimo, Cousine, Tinos), Carlito, Caladea, Open Sans, Roboto, Lato, Cantarell, URW base35, Hack, Inconsolata, Go, Courier Prime, Noto Mono, and the bitmap fonts terminus and X11 misc-fixed. Font paths in the configuration file have to point to fonts in the container (`/usr/share/fonts/`).
Once the container is build, run the executable by providing a folder with DICOM data and an output folder. Both can be mounted to your machine with:

```
docker run --rm -it \
    -v /input/data/folder:/data \
    -v /output/data/folder:/output \
    render_char_to_28x28 \
  renderText -d /data -e png -o /output -c /usr/local/share/render_char_to_28x28/forwardModel.json -t 1
```
The above will generate one pair of images in png format (16-bit color).

Additionally to the information in the forwardModel.json for text placement some command line options can be used to specify for example how many image pairs should be generated.

```
root@xxxx:~/render_char_to_28x28# ./renderText 
Create deep learning data from collection of DICOM files by adding text
annotations.
USAGE: renderText [options]

Options:
  --help            Print this help message.
  --dicom, -d       Directory with DICOM files.
  --output, -o      Output directory.
  --fontfile, -f    Name of the font to be used. Also specific in the config
                    file.
  --targetnum, -t   Number of image pairs to be created. Images are chosen at
                    random from the DICOM folder.
  --config, -c      Configuration file for text generation.
  --export_type, -e File format for output ("dcm" by default, or "png"). Only if
                    the png option is used the PASCAL VOC annotation folder with
                    xml files will be created.
  --random_seed, -s Specify random seed for text placement (default random).
  --batch, -b       A string prepended to the numbered files to allow for
                    repeated creation of samples without overwrite.
  --verbose, -v     Verbose output.
  --markov, -a      A file with domain text. If this option is provided text in
                    images will be generated from a Markov model trained on the
                    text data.
  --letter_spacing, -l Extra space between characters as a fraction of the font
                    size, a single value or a range "min,max" (each line or
                    block picks a random value in the range). Negative values
                    give tight, positive values wide text, e.g. -l -0.1,0.4
                    (default 0). A placement's "letter-spacing" in the config
                    file takes precedence.
  --multiclass, -m  Provide examples for text ("text") and for non-text
                    ("background") objects. Default is that only bounding boxes
                    for actual text are generated.

Examples:
  ./renderText -d data/LIDC-IDRI-0009 -c forwardModel.json \
               -o /tmp/bla -e png -t 100 -v -m
  ./renderText -d data/LIDC-IDRI-0009 -c forwardModel.json \
               -o /tmp/bla -e png -t 100 --letter_spacing=-0.1,0.4
  ./renderText --help
```

Some control over the text and placement on the DICOM images is part of the forwardModel.json control file. Most of the options listed in the control file are now implemented.

Tip: Convert the bounding box json file to a csv by:
```
jq -r '[.[][]] | (map(keys) | add | unique) as $cols | map(. as $row | $cols | map($row[.])) as $rows | $cols, $rows[] | @csv' boundingBoxes.json > boundingBoxes.csv
```

## Output format

In case that the png format is selected as the output format the program will assume that the user also wants the bounding box information in a separate folder annotations/ in the PASCAL VOC XML format. This format consists of a separate xml file for each image file with the information on the annotations placed on the image.

# Convert png files to DICOM

The render_char_to_28x28 program requires DICOM files as a source of the underlying image information. Some of the sources for such data contain only PNG file format coded files. Usually this is done because DICOM meta data can contain sensitive information and the developers of the image resources don't want to or don't know how to anonymize that kind of information. The png162dcm program which is part of this repository can be used to convert such PNG files into DICOM files with a minimal header suitable for render_char_to_28x28.

```
Convert png images (16bit) to DICOM with a random header.
USAGE: png162dcm [options]

Options:
  --help        Print this help message.
  --input, -i   Input PNG file.
  --output, -o  Output directory, if not specified the input folder will be used
                instead.

Examples:
  ./png162dcm -i data/test.png -o /tmp/
  ./png162dcm --help
```

# Enhance pixel manipulations in images

In order to check if an image contains pixel manipulations simple techniques such as adjustements for brightness and contrast are sufficient to recover some hidden information. In order to verify if such regions exist the pngEnhance program is converting an input PNG image using local intensity and contrast adjustments. The resulting image can be used to screen for regions in the image that might retain image information. 

Please be very mindful with this program. It should not be applied to images you do not own. Only apply this technique during development of your own algorihms. Always use in-painting methods to make it impossible to recover removed burned in image information.

```
Enhances a png images (16bit) to make pixel changes more visible.
USAGE: pngEnhance [options]

Options:
  --help              Print this help message.
  --input, -i         Input PNG file.
  --output, -o        Output directory, if not specified the input folder will
                      be used instead.
  --mask_size, -m     Size of the gliding window (default 5, use odd numbers like 3, 5, 7).
  --std_multiple, -m  Multiple of the local standard deviation (default 2.0 to cover 2 times the standard variation).
  --mode, -m          Computational method (MEAN_STD or KURTOSIS/experimental).

Examples:
  ./pngEnhance -i data/test.png -o /tmp/
  ./pngEnhance --help
```
