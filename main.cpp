/*
 ./renderText -d data -o /tmp/ -c forwardModel.json \
                -t 1
*/

// Done: change color of text relative to background
//       may make detection more difficult.. use uniform distribution, maybe exclude intensity of background?
// TODO: there is a gamma correction (use 1.8) needed before using the bitmap alpha value 
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <fstream>
#include <codecvt>
#include <filesystem>
#include <exception>
// #include <stxutif.h>

#include <ft2build.h>
#include FT_FREETYPE_H

// Some gdcm libraries
#include "gdcmAttribute.h"
#include "gdcmDefs.h"
#include "gdcmGlobal.h"
#include "gdcmImage.h"
#include "gdcmImageChangeTransferSyntax.h"
#include "gdcmImageHelper.h"
#include "gdcmImageReader.h"
#include "gdcmImageWriter.h"
#include "gdcmPhotometricInterpretation.h"
#include "gdcmSystem.h"
#include <gdcmUIDGenerator.h>

// boost libraries
#include "boost/date_time.hpp"
#include "boost/filesystem.hpp"
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
// we can also support the xml output
#include <boost/property_tree/xml_parser.hpp>

// argument parsing
#include "json.hpp"
#include "optionparser.h"

// export as an image
#include <boost/gil.hpp>
#include <boost/gil/extension/io/png.hpp>

#include <boost/mpl/vector.hpp>
#include <boost/gil/typedefs.hpp>
#include <boost/gil/extension/dynamic_image/any_image.hpp>
#include <boost/gil/image_view.hpp>
#include <boost/gil/planar_pixel_reference.hpp>
#include <boost/gil/color_convert.hpp>
#include <boost/gil/typedefs.hpp>
#include <boost/gil/image_view_factory.hpp>

#include "markov_chain.h"
#include "text_scene.h"
using namespace markov_chain_model;


// #include <boost/gil/extension/io/png_io.hpp>
// #include <boost/gil/extension/io/png_dynamic_io.hpp>
using namespace boost::gil;
using namespace boost::filesystem;

// Short alias for this namespace
namespace pt = boost::property_tree;
using json = nlohmann::json;

#define WIDTH 280
#define HEIGHT 28

/* origin is the upper left corner */
unsigned char image_buffer[HEIGHT][WIDTH];

/* switch between global mode for one or two class bounding box generation */
bool twoclass = false;

/* Replace this function with something useful. */

void draw_bitmap(FT_Bitmap *bitmap, FT_Int x, FT_Int y)
{
  FT_Int i, j, p, q;
  FT_Int x_max = x + bitmap->width;
  FT_Int y_max = y + bitmap->rows;

  for (i = x, p = 0; i < x_max; i++, p++)
  {
    for (j = y, q = 0; j < y_max; j++, q++)
    {
      if (i < 0 || j < 0 || i >= WIDTH || j >= HEIGHT)
        continue;

      image_buffer[j][i] |= bitmap->buffer[q * bitmap->width + p];
    }
  }
}

void show_image(void)
{
  int i, j;

  for (i = 0; i < HEIGHT; i++)
  {
    for (j = 0; j < WIDTH; j++)
      putchar(image_buffer[i][j] == 0 ? ' ' : image_buffer[i][j] < 64 ? '.'
                                                                      : (image_buffer[i][j] < 128 ? '+' : '*'));
    putchar('\n');
  }
}

void show_json(char *c)
{
  int i, j;

  int label[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
                 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z',
                 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
                 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z'};
  fprintf(stdout, "{ \"label\": [ ");
  int sizeOfLabel = sizeof(label) / sizeof(*label);
  for (int i = 0; i < sizeOfLabel; i++)
  {
    if (label[i] == (int)c[0])
      fprintf(stdout, "1");
    else
      fprintf(stdout, "0");
    if (i < sizeOfLabel - 1)
      fprintf(stdout, ",");
  }
  fprintf(stdout, " ],\n");

  fprintf(stdout, "  \"image\": [ ");
  for (i = 0; i < HEIGHT; i++)
  {
    for (j = 0; j < WIDTH; j++)
    {
      fprintf(stdout, "%d", (int)image_buffer[i][j]);
      if (!((i == HEIGHT - 1 && j == WIDTH - 1)))
        fprintf(stdout, ",");
    }
  }
  fprintf(stdout, " ] }\n");
}

struct Arg : public option::Arg
{
  static option::ArgStatus Required(const option::Option &option, bool)
  {
    return option.arg == 0 ? option::ARG_ILLEGAL : option::ARG_OK;
  }
  static option::ArgStatus Empty(const option::Option &option, bool)
  {
    return (option.arg == 0 || option.arg[0] == 0) ? option::ARG_OK : option::ARG_IGNORE;
  }
};

enum optionIndex
{
  UNKNOWN,
  FONTFILE,
  OUTPUT,
  DICOMS,
  CONFIG,
  HELP,
  TARGETNUM,
  EXPORTTYPE,
  RANDOMSEED,
  VERBOSE,
  BATCH,
  TWOCLASS,
  MARKOV,
  LETTERSPACING
};
const option::Descriptor usage[] = {
    {UNKNOWN, 0, "", "", option::Arg::None,
     "Annotation detection sample data: Create deep learning data from collections of DICOM files by adding text annotations.\n"
     "USAGE: renderText [options]\n\n"
     "Options:"},
    {HELP, 0, "", "help", Arg::None, "  --help  \tPrint this help message."},
    {DICOMS, 0, "d", "dicom", Arg::Required, "  --dicom, -d  \tDirectory with DICOM files."},
    {OUTPUT, 0, "o", "output", Arg::Required, "  --output, -o  \tOutput directory."},
    {FONTFILE, 0, "f", "fontfile", Arg::Required,
     "  --fontfile, -f  \tName of the font to be used. Also specific in the config file."},
    {TARGETNUM, 0, "t", "targetnum", Arg::Required,
     "  --targetnum, -t \tNumber of image pairs to be created. Images are chosen at random from the DICOM folder."},
    {CONFIG, 0, "c", "config", Arg::Required,
     "  --config, -c \tConfiguration file for text generation."},
    {EXPORTTYPE, 0, "e", "export_type", Arg::Required,
     "  --export_type, -e \tFile format for output (\"dcm\" by default, or \"png\"). Only if the png option is used the PASCAL VOC annotation folder with xml files will be created."},
    {RANDOMSEED, 0, "s", "random_seed", Arg::Required,
     "  --random_seed, -s \tSpecify random seed for text placement (default random)."},
    {BATCH, 0, "b", "batch", Arg::Required,
     "  --batch, -b \tA string prepended to the numbered files to allow for repeated creation of samples without overwrite."},
    {VERBOSE, 0, "v", "verbose", Arg::None,
     "  --verbose, -v \tVerbose output."},
    {MARKOV, 0, "a", "markov", Arg::Required, "  --markov, -a \tA file with domain text. If this option is provided text in images will be generated from a Markov model trained on the text data."},
    {LETTERSPACING, 0, "l", "letter_spacing", Arg::Required,
     "  --letter_spacing, -l \tExtra space between characters as a fraction of the font size, a single value or a range \"min,max\" "
     "(each line or block picks a random value in the range). Negative values give tight, positive values wide text, "
     "e.g. -l -0.1,0.4 (default 0). A placement's \"letter-spacing\" in the config file takes precedence."},
    {TWOCLASS, 0, "m", "multiclass", Arg::None,
     "  --multiclass, -m \tProvide examples for text (\"text\") and for non-text (\"background\") objects. Default is that only bounding boxes for actual text are generated."},
    {UNKNOWN, 0, "", "", Arg::None,
     "\nExamples:\n"
     "  ./renderText -d data/LIDC-IDRI-0009 -c forwardModel.json \\\n"
     "               -o /tmp/bla -e png -t 100 -v -m\n"
     "  ./renderText -d data/LIDC-IDRI-0009 -c forwardModel.json \\\n"
     "               -o /tmp/bla -e png -t 100 --letter_spacing=-0.1,0.4\n"
     "  ./renderText --help\n"},
    {0, 0, 0, 0, 0, 0}};

// get a list of all the DICOM files we should use
std::vector<std::string> listFilesSTD(const std::vector<std::string> &paths, bool verbose)
{
  std::vector<std::string> files;
  std::string extension;

  for (int i = 0; i < paths.size(); i++)
  {
    std::string path = paths[i];
    for (boost::filesystem::recursive_directory_iterator end, dir(path); dir != end; ++dir)
    {
      // std::cout << *dir << "\n";  // full path
      if (is_regular_file(dir->path()))
      {
        // reading zip and tar files might take a lot of time.. filter out here
        boost::filesystem::path bpath(dir->path());
        extension = bpath.extension().string();
        if (extension == ".tar" || extension == ".gz" || extension == ".zip" || extension == ".tgz" ||
            extension == ".bz2")
          continue;
        files.push_back(dir->path().c_str());
        if ((files.size() % 2000) == 0 && verbose)
        {
          fprintf(stdout, "[listing file names %'5lu...]\r", files.size());
          fflush(stdout);
        }
      }
    }
  }
  if (verbose)
    fprintf(stdout, "[Listing file names done. %'5lu files found.]\r", files.size());

  // directory order depends on the file system: sort, so a random seed gives the same images everywhere
  std::sort(files.begin(), files.end());
  return files;
}

// It might be better to use a markov chain model at least here
// this works if we use https://github.com/jsvine/markovify and
// a corpus of Norwegian text. Preferably we would use text that
// actively is added to images - so some technical text including
// medical and anatomical words.
std::vector<std::u32string> generateRandomText(int len)
{
  std::vector<std::u32string> tmp_s;
  // static const unsigned char alphanum[] =
  //    "0123456789      /_-.ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

  // std::string unicodeChars = std::string(
  //    u8"0123456789      /_-.ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyzøæåöüä");

  std::vector<std::u32string> unicodeChars = {
      U"0", U"1", U"2", U"3", U"4", U"5", U"6", U"7", U"8", U"9", U" ", U" ", U" ", U" ",
      U" ", U" ", U"/", U"_", U"-", U".", U"A", U"B", U"C", U"D", U"E", U"F", U"G", U"H",
      U"I", U"J", U"K", U"L", U"M", U"N", U"O", U"P", U"Q", U"R", U"S", U"T", U"U", U"V",
      U"W", U"X", U"Y", U"Z", U"a", U"b", U"c", U"d", U"e", U"f", U"g", U"h", U"i", U"j",
      U"k", U"l", U"m", U"n", U"o", U"p", U"q", U"r", U"s", U"t", U"u", U"v", U"w", U"x",
      U"y", U"z", U"ø", U"æ", U"å", U"ö", U"ü", U"ä", U"(", U")", U"]", U"["};

  // tmp_s.reserve(len);

  // for (int i = 0; i < len; ++i)
  //  tmp_s += alphanum[std::rand() % (sizeof(alphanum) - 1)];
  // for (int i = 0; i < len; ++i)
  //  tmp_s += unicodeChars[std::rand() % (unicodeChars.size() - 1)];
  for (int i = 0; i < len; ++i)
  {
    int idx = std::rand() % (unicodeChars.size() - 1);
    while ((i == 0 || i == len - 1) && unicodeChars[idx] == U" ")
    {
      // I don't accept that
      idx = std::rand() % (unicodeChars.size() - 1); // try again
    }
    tmp_s.push_back(unicodeChars[idx]);
  }

  // std::cout << tmp_s << std::endl;
  // std::cout << unicodeChars << std::endl;
  return tmp_s;
}

std::string generateMarkovText(int len, markov_chain &model)
{

  // check if the model has been trained yet
  if ( model.num_states() == 0 ) {
    fprintf(stderr, "Error: there is no sample added to the model yet.\n");
    exit(-1);
  }

  const std::string delimiter(" ");
  std::vector<std::string> first_words = { "Now", "Then", "Whilst", "She", "He", "It", "Look", "Ah!", "Come", "The", "True", "There" };
  first_words.push_back(model.randomString());
  //first_words.push_back(model.randomString());
  //first_words.push_back(model.randomString());
  std::reverse(first_words.begin(), first_words.end());

  std::ostringstream o;
  for (const std::string &word : first_words) {
    try
      {
        model.generate_data(o, delimiter, word, [](const std::string &curr_word) -> bool
        {
          // check for a period to end our sentence
          return curr_word.back() == '.';
        });
      }
      catch (std::exception &e)
      {
        // std::cout << "Data generation failed starting from word '" << word << "'. Reason: " << e.what() << std::endl;
        // don't print out anything
      }
  }
  // get the strings out
  std::string aa(o.str());

  return aa;
}


// text for text_scene.h
std::u32string randomTextU32(int len)
{
  std::u32string s;
  for (auto &c : generateRandomText(len))
    s += c;
  return s;
}
static markov_chain *g_markov = nullptr;
std::u32string markovTextU32(int len)
{
  std::u32string s = scene::toU32(generateMarkovText(len, *g_markov));
  while (!s.empty() && s.front() == U' ')
    s.erase(s.begin());
  if ((int)s.size() > len)
  {
    size_t cut = s.find_last_of(U' ', len);
    s = s.substr(0, (cut != std::u32string::npos && cut > 0) ? cut : len);
  }
  return s;
}

// The idea is to load all the glyphs from a predefined text and check
// if any one of them is missing. Return the proportion of missing glyphs [0..1].
float proportionOfGlyphsMissing(std::string font_file_name, int face_index, int font_size) {
  std::vector<std::u32string> unicodeChars = {
      U"0", U"1", U"2", U"3", U"4", U"5", U"6", U"7", U"8", U"9", U" ", U" ", U" ", U" ",
      U" ", U" ", U"/", U"_", U"-", U".", U"A", U"B", U"C", U"D", U"E", U"F", U"G", U"H",
      U"I", U"J", U"K", U"L", U"M", U"N", U"O", U"P", U"Q", U"R", U"S", U"T", U"U", U"V",
      U"W", U"X", U"Y", U"Z", U"a", U"b", U"c", U"d", U"e", U"f", U"g", U"h", U"i", U"j",
      U"k", U"l", U"m", U"n", U"o", U"p", U"q", U"r", U"s", U"t", U"u", U"v", U"w", U"x",
      U"y", U"z", U"ø", U"æ", U"å", U"ö", U"ü", U"ä", U"(", U")", U"]", U"["};
  FT_Library library;
  FT_Face face;
  FT_GlyphSlot slot;
  FT_Matrix matrix; /* transformation matrix */
  //FT_Vector pen;    /* untransformed origin  */
  FT_Error error;
  float angle = 0;                     // ( 25.0 / 360 ) * 3.14159 * 2;      /* use 25 degrees     */
  //int target_height = HEIGHT;

  error = FT_Init_FreeType(&library); /* initialize library */
  /* error handling omitted */
  if (error != 0)
  {
    fprintf(stderr,
            "Error: The freetype libbrary could not be initialized with this font.\n");
    exit(-1);
  }

  error = FT_New_Face(library, font_file_name.c_str(), face_index, &face); /* create face object */
  if (face == NULL)
  {
    fprintf(stderr, "Error: no face found, provide the filename of a ttf file...\n");
    return 1.0; // could not even get started 
  }
  float font_size_in_pixel = font_size;
  error = FT_Set_Char_Size(face, font_size_in_pixel * 64, 0, 96, 0); /* set character size */
  if (error != 0) {
    return 1.0; // could not even get started with this font and the given size
  }
  slot = face->glyph;

  /* set up matrix */
  matrix.xx = (FT_Fixed)(cos(angle) * 0x10000L);
  matrix.xy = (FT_Fixed)(-sin(angle) * 0x10000L);
  matrix.yx = (FT_Fixed)(sin(angle) * 0x10000L);
  matrix.yy = (FT_Fixed)(cos(angle) * 0x10000L);

  /* the pen position in 26.6 cartesian space coordinates; */
  /* start at (300,200) relative to the upper left corner  */
  //pen.x = 1 * 64;
  //pen.y = (target_height - 20) * 64;

  float countMissing = 0;
  for (int n = 0; n < unicodeChars.size(); n++)
  {
    /* set transformation */
    // FT_Set_Transform(face, &matrix, &pen);
    /* load glyph image into the slot (erase previous one) */
    // unsigned long c = FT_Get_Char_Index(face, text2print[n]);
    // error = FT_Load_Glyph(face, c, FT_LOAD_RENDER);
    if (FT_Get_Char_Index(face, unicodeChars[n][0]) == 0) {
      countMissing += 1.0f;
      continue;    
    }

    error = FT_Load_Char(face, unicodeChars[n][0], FT_LOAD_RENDER);
    if (error)
      countMissing += 1.0f;
  }
  // everything is fine
  fprintf(stdout, "font check: %0.2f%% characters missing for %s [font size: %d]\n", 100.0f*(countMissing / unicodeChars.size()), font_file_name.c_str(), font_size);
  return countMissing / unicodeChars.size();
}

void exportBoundingBoxesAsXML(json boundingBoxes, std::string path, std::string folderWithText)
{
  // we convert the json to a property_tree to save as XML

  for (json::iterator it = boundingBoxes.begin(); it != boundingBoxes.end(); ++it)
  {
    std::string dcmFileName = it.key();
    std::string outputfilename;
    int width = 0;
    int height = 0;
    int depth = 3;
    std::string class_string;

    boost::property_tree::ptree pt;
    boost::property_tree::ptree annotation;

    boost::property_tree::ptree segmented;
    segmented.put_value(0);
    annotation.push_back(std::make_pair("segmented", segmented));

    boost::property_tree::ptree folder;
    folder.put_value(path);
    annotation.push_back(std::make_pair("folder", folder));

    boost::property_tree::ptree pathNode;
    pathNode.put_value(folderWithText);
    annotation.push_back(std::make_pair("path", pathNode));

    boost::property_tree::ptree source;
    boost::property_tree::ptree database;
    database.put_value("Unknown");
    source.push_back(std::make_pair("database", database));
    annotation.push_back(std::make_pair("source", source));

    for (json::iterator it2 = it.value().begin(); it2 != it.value().end(); ++it2)
    {
      // std::cout << it.key() << " : " << it2.value() << "\n";
      // fprintf(stdout, "%s\n", it2.key().c_str());
      // std::string k = it2.key();
      // fprintf(stdout, "done with key\n");
      //  now do the keys in each object
      boost::property_tree::ptree object;
      boost::property_tree::ptree entry;
      entry.put_value(std::string("Unspecified"));
      object.push_back(std::make_pair("pose", entry));
      entry.put_value(0);
      object.push_back(std::make_pair("truncated", entry));
      object.push_back(std::make_pair("difficult", entry));

      boost::property_tree::ptree box;
      for (json::iterator it3 = it2.value().begin(); it3 != it2.value().end(); ++it3)
      {
        std::string k = it3.key();
        if (k == "filename")
        {
          outputfilename = it3.value(); // should be always the same filename
        }
        if (k == "class")
        {
          class_string = it3.value();
          entry.put_value(std::string(class_string));
          object.push_back(std::make_pair("name", entry));
        }
        if (k == "imagewidth")
        {
          width = it3.value();
        }
        if (k == "imageheight")
        {
          height = it3.value();
        }
        if (k == "xmin" || k == "xmax" || k == "ymin" || k == "ymax")
        {
          int v = it3.value();
          boost::property_tree::ptree entry;
          entry.put_value(v);
          box.push_back(std::make_pair(k, entry));
        }
      }
      object.push_back(std::make_pair("bndbox", box));
      annotation.push_back(std::make_pair("object", object));
    }
    boost::property_tree::ptree fn;
    fn.put_value(outputfilename);
    annotation.push_back(std::make_pair("filename", fn));

    boost::property_tree::ptree sizeNode;
    boost::property_tree::ptree widthNode;
    widthNode.put_value(width);
    boost::property_tree::ptree heightNode;
    heightNode.put_value(height);
    boost::property_tree::ptree depthNode;
    depthNode.put_value(depth);
    sizeNode.push_back(std::make_pair("width", widthNode));
    sizeNode.push_back(std::make_pair("height", heightNode));
    sizeNode.push_back(std::make_pair("depth", depthNode));
    annotation.push_back(std::make_pair("size", sizeNode));

    pt.push_back(std::make_pair("annotation", annotation));

    const boost::property_tree::xml_writer_settings<std::string> w(' ', 2);
    std::string filename = path + "/" + outputfilename.replace(outputfilename.end() - 4, outputfilename.end(), "") + ".xml";
    //  fprintf(stdout, "write to file %s\n", filename.c_str());
    boost::property_tree::write_xml(filename, pt, std::locale(), w);
  }
}

// for debugging use:
//    cmake -DCMAKE_BUILD_TYPE=Debug
int main(int argc, char **argv)
{
  setlocale(LC_NUMERIC, "en_US.utf-8");
  // std::srand(std::time(0));
  // std::srand((unsigned)time(NULL) * getpid());

  argc -= (argc > 0);
  argv += (argc > 0); // skip program name argv[0] if present

  option::Stats stats(usage, argc, argv);
  std::vector<option::Option> options(stats.options_max);
  std::vector<option::Option> buffer(stats.buffer_max);
  option::Parser parse(usage, argc, argv, &options[0], &buffer[0]);

  if (parse.error())
    return 1;

  if (options[HELP] || argc == 0)
  {
    option::printUsage(std::cout, usage);
    return 0;
  }

  std::vector<std::string> dicom_paths;
  std::string configfile_path = "";
  std::string output = "";    // directory path
  std::string font_path = ""; // "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf";
  unsigned int random_seed = (unsigned)time(NULL) * getpid();
  std::string target_type = "dcm";
  std::string batch_string = "";

  // if we use a text file to generate text we need such a model
  markov_chain markov_model_text_generation;

  int target = 1;
  bool verbose = false;
  double letter_spacing_lo = 0.0, letter_spacing_hi = 0.0;

  for (option::Option *opt = options[UNKNOWN]; opt; opt = opt->next())
    std::cout << "Unknown option: " << std::string(opt->name, opt->namelen) << "\n";

  for (int i = 0; i < parse.optionsCount(); ++i)
  {
    option::Option &opt = buffer[i];
    // fprintf(stdout, "Argument #%d is ", i);
    switch (opt.index())
    {
    case HELP:
      // not possible, because handled further above and exits the program
      break;
    case VERBOSE:
      verbose = true;
      break;
    case TWOCLASS:
      twoclass = true;
      break;
    case DICOMS:
      if (opt.arg)
      {
        // fprintf(stdout, "--input '%s'\n", opt.arg);
        // check if the path exists and cancel if not
        if (!boost::filesystem::exists(opt.arg) || !boost::filesystem::is_directory(opt.arg)) {
          fprintf(stderr, "Error: data directory (%s) could not be found.\n", opt.arg);
          exit(-1);
        }
        dicom_paths.push_back(opt.arg);
      }
      else
      {
        fprintf(stdout, "--dicoms needs a directory specified\n");
        exit(-1);
      }
      break;
    case OUTPUT:
      if (opt.arg)
      {
        // fprintf(stdout, "--output '%s'\n", opt.arg);
        output = opt.arg;
      }
      else
      {
        fprintf(stdout, "--output needs a directory specified\n");
        exit(-1);
      }
      break;
    case BATCH:
      if (opt.arg)
      {
        // fprintf(stdout, "--output '%s'\n", opt.arg);
        batch_string = opt.arg;
      }
      else
      {
        fprintf(stdout, "--batch needs a string specified\n");
        exit(-1);
      }
      break;
    case FONTFILE:
      if (opt.arg)
      {
        // fprintf(stdout, "--output '%s'\n", opt.arg);
        font_path = opt.arg;
      }
      else
      {
        fprintf(stdout, "--fontfile needs a font file specified\n");
        exit(-1);
      }
      break;
    case TARGETNUM:
      if (opt.arg)
      {
        // fprintf(stdout, "--output '%s'\n", opt.arg);
        target = std::stoi(opt.arg);
      }
      else
      {
        fprintf(stdout, "--targetnum needs a number as an argument\n");
        exit(-1);
      }
      break;
    case RANDOMSEED:
      if (opt.arg)
      {
        // fprintf(stdout, "--output '%s'\n", opt.arg);
        random_seed = std::stoi(opt.arg);
      }
      else
      {
        fprintf(stdout, "--random_seed needs a number as an argument\n");
        exit(-1);
      }
      break;
    case CONFIG:
      if (opt.arg)
      {
        // fprintf(stdout, "--output '%s'\n", opt.arg);
        configfile_path = opt.arg;
      }
      else
      {
        fprintf(stdout, "--config needs a file name specified\n");
        exit(-1);
      }
      break;
    case EXPORTTYPE:
      if (opt.arg)
      {
        // fprintf(stdout, "--output '%s'\n", opt.arg);
        target_type = opt.arg;
        if (target_type != "png")
        {
          target_type = "dcm";
        }
      }
      else
      {
        fprintf(stdout, "--target_type needs dcm or png\n");
        exit(-1);
      }
      break;
    case LETTERSPACING:
    {
      // "value" or "min,max"
      std::string a = opt.arg ? opt.arg : "";
      size_t comma = a.find(',');
      char *end_lo = nullptr, *end_hi = nullptr;
      std::string s_lo = a.substr(0, comma), s_hi = comma == std::string::npos ? s_lo : a.substr(comma + 1);
      double lo = std::strtod(s_lo.c_str(), &end_lo), hi = std::strtod(s_hi.c_str(), &end_hi);
      if (s_lo.empty() || s_hi.empty() || *end_lo != 0 || *end_hi != 0 || !std::isfinite(lo) || !std::isfinite(hi) ||
          std::min(lo, hi) < -1.0 || std::max(lo, hi) > 5.0)
      {
        fprintf(stderr, "Error: --letter_spacing needs a number or a range \"min,max\" in [-1, 5] (fraction of the font size), got \"%s\"\n", a.c_str());
        exit(-1);
      }
      letter_spacing_lo = std::min(lo, hi);
      letter_spacing_hi = std::max(lo, hi);
      break;
    }
    case MARKOV:
      if (opt.arg) {
        // train the model
        // markov_model_text_generation
        std::ifstream ifs(opt.arg);
        size_t last_state = -1;
        std::string word;
        while (ifs >> word) {
            last_state = markov_model_text_generation.record_sample(word, last_state);
        }
      } else {
        fprintf(stderr, "--markov needs a text file path as argument");
        exit(-1);
      }
      break;
    case UNKNOWN:
      // not possible because Arg::Unknown returns ARG_ILLEGAL
      // which aborts the parse with an error
      break;
    }
  }
  std::srand(random_seed);
  int font_size = 12;
  int face_index;

  // we should parse the config file
  pt::ptree root;
  bool configFileExists = false;
  std::string dn = configfile_path;
  struct stat stat_buffer;
  if (!(stat(dn.c_str(), &stat_buffer) == 0))
  {
    configFileExists = false;
  }
  else
  {
    configFileExists = true;
    if (verbose)
      fprintf(stdout, "  Found config file in: %s\n", configfile_path.c_str());
  }
  std::vector<std::string> font_paths;
  std::vector<std::vector<int>> font_sizes;   // pick a random size from these
  std::vector<std::vector<int>> face_indexes; // if the font has more than one face index
  if (configFileExists)
  {
    pt::read_json(configfile_path.c_str(), root);
    if (verbose)
    {
      fprintf(stdout, "Found model in config file \"%s\"\n\n",
              root.get_child("model").get_value<std::string>().c_str());
      fprintf(stdout, "%s\n", root.get_child("description").get_value<std::string>().c_str());
    }
    if (font_path != "")
    {
      // a font_path could be a real file or a wildcard string
      boost::filesystem::path bdir(font_path);
      if (boost::filesystem::is_directory(bdir) && boost::filesystem::exists(bdir))
      {
        // directory exists
        // search for any ttf files
        std::string extension;
        boost::filesystem::recursive_directory_iterator end, dir(font_path);
        while (dir != end) {
        // for (boost::filesystem::recursive_directory_iterator end, dir(font_path); dir != end; ++dir)
        // {
          if (is_regular_file(dir->path()))
          {
            boost::filesystem::path bpath(dir->path());
            extension = bpath.extension().string();
            if (extension != ".ttf") {
              ++dir;
              continue;
            }
            // we should check if this font, font-size, index is suitable
            // proportionOfGlyphsMissing
            std::vector<int> this_font_sizes;
            for (int fs = 6; fs < 14; fs+=2) {
              if (proportionOfGlyphsMissing(std::string(dir->path().c_str()), 0, fs) < 0.1)
                this_font_sizes.push_back(fs);
            }
            if (this_font_sizes.size() == 0) {
              ++dir;
              continue; // do not use this font
            }

            font_paths.push_back(dir->path().c_str());
            font_sizes.push_back(this_font_sizes);

            std::vector<int> this_face_indexes;
            this_face_indexes.push_back(0);
            face_indexes.push_back(this_face_indexes);
          }
          try {
            ++dir;
          } catch( const std::exception&  ex) {
            fprintf(stderr, "Can't enter directory/file: %s, skip.\n", ex.what());
            //dir.disable_recursion_pending();
            continue;
          }
        }
      }
      else if (boost::filesystem::is_regular_file(font_path) && boost::filesystem::exists(font_path))
      {
        // add the manually specified font to the font_paths array
        std::vector<int> this_font_sizes;
        for (int fs = 6; fs < 18; fs+=2) {
          if (proportionOfGlyphsMissing(font_path, 0, fs) < 0.1)
            this_font_sizes.push_back(fs);
        }
        if (this_font_sizes.size() > 0) {
          font_paths.push_back(font_path);
          // add some default sizes as well
          font_sizes.push_back(this_font_sizes);

          std::vector<int> this_face_indexes;
          this_face_indexes.push_back(0);
          face_indexes.push_back(this_face_indexes);
        }
      }
    }

    //
    // Check for a random font
    //
    if (font_path == "")
    {
      auto bounds = root.get_child("logic").get_child("font").equal_range("");
      for (auto iter = bounds.first; iter != bounds.second; ++iter)
      {
        std::string fname = iter->second.get_child("name").get_value<std::string>();
        // check if the file exists first
        struct stat buf;
        if (!(stat(fname.c_str(), &buf) == 0))
        {
          fprintf(stderr,
                  "Warning: font \"%s\" not found.\n", fname.c_str());
          continue;
        }

        font_paths.push_back(fname);
        // now read the sizes for this font
        auto bounds2 = iter->second.get_child("sizes").equal_range("");
        std::vector<int> this_font_sizes;
        for (auto iter2 = bounds2.first; iter2 != bounds2.second; ++iter2)
        {
          int val = iter2->second.get_value<int>();
          this_font_sizes.push_back(val);
        }
        font_sizes.push_back(this_font_sizes);
        //
        auto bounds3 = iter->second.get_child("face_indexes").equal_range("");
        std::vector<int> this_face_indexes;
        for (auto iter3 = bounds3.first; iter3 != bounds3.second; ++iter3)
        {
          int val = iter3->second.get_value<int>();
          this_face_indexes.push_back(val);
        }
        face_indexes.push_back(this_face_indexes);
      }
      if (font_paths.size() > 0)
      {
        int idx = std::rand() % font_paths.size();
        font_path = font_paths[idx]; // use a random font
        int idx2 = std::rand() % font_sizes[idx].size();
        font_size = font_sizes[idx][idx2];
        int idx3 = std::rand() % face_indexes[idx].size();
        face_index = face_indexes[idx][idx3];
        if (verbose)
          fprintf(stdout,
                  "Selected a font [%d] from the config file (%lu font%s found). Size is %d. Face "
                  "index is: %d.\n",
                  idx, font_paths.size(), font_paths.size() > 1 ? "s" : "", font_size, face_index);
      }
    }
    if (font_path == "")
    {
      fprintf(stderr,
              "Error: no font path specified in either config file or on the command line.");
      exit(-1);
    }
  }
  dn = font_path;
  struct stat buf;
  if (!(stat(dn.c_str(), &buf) == 0))
  {
    fprintf(stderr,
            "Error: no font provided. Use the -f option and provide the name of a ttf file.\n");
    exit(-1);
  }

  //
  // Read in the image contrasts
  //
  std::vector<std::vector<float>> image_contrasts; // lower [min%, max%], upper [min%, max%]
  if (configFileExists)
  {
    pt::read_json(configfile_path.c_str(), root);
    auto bounds = root.get_child("logic").get_child("image_contrasts").equal_range("");
    for (auto iter = bounds.first; iter != bounds.second; ++iter)
    {
      std::string fname = iter->second.get_child("name").get_value<std::string>();
      // now read the sizes for this font
      auto bounds2 = iter->second.get_child("min").equal_range("");
      std::vector<float> this_contrast;
      for (auto iter2 = bounds2.first; iter2 != bounds2.second; ++iter2)
      {
        float val = iter2->second.get_value<float>();
        this_contrast.push_back(val);
      }
      //
      auto bounds3 = iter->second.get_child("max").equal_range("");
      for (auto iter3 = bounds3.first; iter3 != bounds3.second; ++iter3)
      {
        float val = iter3->second.get_value<float>();
        this_contrast.push_back(val);
      }
      image_contrasts.push_back(this_contrast);
    }
  }
  if (verbose)
    fprintf(stdout, "Found %ld contrast range%s to choose from.\n", image_contrasts.size(), image_contrasts.size() > 1 ? "s" : "");
  float image_contrastx = 0.0f, image_contrasty = 1.0f; // chosen for every image


  // we should find all DICOM files
  fprintf(stdout, "\n");
  std::vector<std::string> files = listFilesSTD(dicom_paths, true);
  fprintf(stdout, "\n");
  if (files.empty())
  {
    if (dicom_paths.empty())
      fprintf(stderr, "Error: no DICOM directory given, use --dicom <directory>.\n");
    else
    {
      fprintf(stderr, "Error: no image files found in");
      for (const std::string &p : dicom_paths)
        fprintf(stderr, " \"%s\"", p.c_str());
      fprintf(stderr, ".\n");
    }
    exit(-1);
  }
  // fprintf(stdout, "found %'ld files\n", files.size());

  // We will generate images randomly --- but we could generate one for each as well.

  FT_Library library;

  double angle;
  int target_height;
  int n, num_chars;
  // char *json;

  //  if (argc < 3) {
  //    fprintf(stderr, "usage: %s font_file.ttf sample-text json|text\n", argv[0]);
  //    exit(1);
  //  }

  int font_length = 20;

  // check for the available fonts first
  if (font_paths.size() == 0)
  {
    fprintf(stderr, "Error: No valid font files specified\n");
    exit(-1);
  }
  if (font_sizes.size() < font_paths.size())
  {
    // assert that size of font_sizes is same as size of font_paths
    while (font_sizes.size() < font_paths.size())
    {
      // add a default size array
      std::vector<int> this_font_sizes = {6, 8, 10, 11, 12};
      font_sizes.push_back(this_font_sizes);
    }
  }
  if (face_indexes.size() < font_paths.size())
  {
    while (face_indexes.size() < font_paths.size())
    {
      std::vector<int> this_face_indexes = {0};
      face_indexes.push_back(this_face_indexes);
    }
  }

  // const char *filename = font_path.c_str(); /* first argument     */
  // std::map<std::string, std::vector<bbox_t>> boundingBoxes;
  // the text layout of the configuration (text_scene.h)
  json config_json = json::object();
  if (configFileExists)
  {
    std::ifstream cf(configfile_path);
    config_json = json::parse(cf);
  }
  scene::Scene text_scene(config_json, font_paths, font_sizes, face_indexes, verbose);
  text_scene.randomText = randomTextU32;
  text_scene.setLetterSpacing(letter_spacing_lo, letter_spacing_hi);
  if (markov_model_text_generation.num_states() > 0)
  {
    g_markov = &markov_model_text_generation;
    text_scene.markovText = markovTextU32;
  }

  json boundingBoxes = json::object();
  int bboxCounter = 0;
  for (int i = 0; i < target; i++)
  { // how many images
    fprintf(stdout, "[ create file %d/%d ]\r", i + 1, target);
    fflush(stdout);
    // Seed every image from the random seed and its index: generating DICOM UIDs (libuuid) reseeds the C library
    // random generator that std::rand() uses, which made runs with the same seed differ.
    std::srand(random_seed + 1000003u * (unsigned)i);
    json bboxes = json::array(); // all the bounding boxes for the current image
    //
    // for every new DICOM image we randomize some things
    //
    // fprintf(stdout, "font paths size is: %lu\n", font_paths.size());
    // fflush(stdout);
    int idx = std::rand() % font_paths.size();
    font_path = font_paths[idx]; // use a random font
    // fprintf(stdout, "font sizes array is: %d\n", font_sizes.size());
    int idx2 = std::rand() % font_sizes[idx].size();
    font_size = font_sizes[idx][idx2];
    int idx3 = std::rand() % face_indexes[idx].size();
    face_index = face_indexes[idx][idx3];
    if (verbose)
      fprintf(stdout,
              "\nSelected a font [%d] from the config file (%lu font%s found). Size is %d. Face "
              "index is: %d.\n",
              idx, font_paths.size(), font_paths.size() > 1 ? "s" : "", font_size, face_index);
    const char *filename = font_path.c_str(); /* first argument     */

    FT_Face face;
    FT_GlyphSlot slot;
    FT_Matrix matrix; /* transformation matrix */
    FT_Vector pen;    /* untransformed origin  */
    FT_Error error;
    gdcm::ImageReader reader;

    // the data is written into image so we need to clear it first before writing again in this
    // loop
    memset(image_buffer, 0, HEIGHT * WIDTH);

    //
    // lets read in a random DICOM image (check that it is a DICOM image...)
    //
    bool foundDICOM = false;
    int pickImageIdx;
    int maxIter = 100;
    while (maxIter > 0)
    {
      pickImageIdx = std::rand() % files.size();
      // to check for DICOM lets use the normal gdcm::Read and CanRead
      gdcm::Reader r;
      r.SetFileName(files[pickImageIdx].c_str());
      if (r.CanRead() != true)
      {
        maxIter--;
        if (verbose)
          fprintf(stdout, "read failed [%d] for \"%s\"... try next\n", maxIter,
                  files[pickImageIdx].c_str());
        continue; // try again
      }

      reader.SetFileName(files[pickImageIdx].c_str());
      if (verbose)
        fprintf(stdout, "Try to read \"%s\"\n", files[pickImageIdx].c_str());
      if (!reader.Read())
      {
        maxIter--;
        fprintf(stdout, "read failed... try next\n");
        continue; // try again
      }
      foundDICOM = true;
      break;
    }
    if (!foundDICOM)
    {
      fprintf(stderr, "Error: I tried to find a DICOM image I could read. I could not...\n");
      exit(-1);
    }
    else
    {
      if (verbose)
        fprintf(stdout, "  DICOM file: \"%s\"\n", files[pickImageIdx].c_str());
      // bbox.insert(std::pair<std::string, std::string>("filename", files[pickImageIdx].c_str()));
    }
    const gdcm::Image &iimage = reader.GetImage();
    // we should probably change the transfer syntax here, uncompress JPEG2000 so that
    // we can write out the image pair uncompressed...
    gdcm::ImageChangeTransferSyntax change;
    // change.SetTransferSyntax(gdcm::TransferSyntax::JPEG2000Lossless);
    // change.SetTransferSyntax(gdcm::TransferSyntax::JPEGLosslessProcess14_1);
    change.SetTransferSyntax(gdcm::TransferSyntax::ImplicitVRLittleEndian);
    change.SetInput(iimage);
    bool b = change.Change();
    if (!b)
    {
      std::cerr << "Could not change the Transfer Syntax" << std::endl;
      return 1;
    }
    // unsigned int n_dim = image.GetNumberOfDimensions();
    // const unsigned int *dims = image.GetDimensions();
    // Origin
    // const double *origin = image.GetOrigin();

    gdcm::File &file = reader.GetFile();
    gdcm::DataSet &ds = file.GetDataSet();
    const gdcm::Image &change_image = change.GetOutput();
    const gdcm::PhotometricInterpretation &pi = change_image.GetPhotometricInterpretation();
    // We need to check what the phometric interpretation is. We cannot handle all of them.
    if (pi != gdcm::PhotometricInterpretation::MONOCHROME2)
    {
      fprintf(stderr, "Warning: We only understand MONOCHROME2, skip \"%s\" for this image %s.\n", gdcm::PhotometricInterpretation::GetPIString(pi), files[pickImageIdx].c_str());
      // we could change the interpreation as well
      /*        gdcm::ImageChangePhotometricInterpretation icpi;
         icpi.SetInput(image);
         icpi.SetPhotometricInterpretation(gdcm::PhotometricInterpretation::MONOCHROME2);
         if (!icpi.Change())
         {
           itkExceptionMacro(<< "Failed to change to Photometric Interpretation");
         }
         itkWarningMacro(<< "Converting from MONOCHROME1 to MONOCHROME2 may impact the meaning of
         DICOM attributes related " "to pixel values."); image = icpi.GetOutput(); */

      continue;
    }
    unsigned short xmax;
    unsigned short ymax;

    // image dimensions
    std::vector<unsigned int> extent = gdcm::ImageHelper::GetDimensionsValue(reader.GetFile());

    xmax = (unsigned short)extent[0];
    ymax = (unsigned short)extent[1];

    gdcm::PixelFormat pf = change_image.GetPixelFormat();
    // pf could be gdcm::PixelFormat::INT8, or INT16, etc...
    // We need to change our cast further down on the pixel data.
    unsigned short pixelsize;
    int bitsAllocated = pf.GetBitsAllocated(); // could be 8 or 16
    if ((bitsAllocated % 8) != 0)
    {
      fprintf(stderr, "Warning: BitsAllocated is not a multiple of 8, could be a segmentation object, skip file \"%s\".\n", files[pickImageIdx].c_str());
      continue;
    }
    pixelsize = pf.GetPixelSize();
    if (verbose)
      fprintf(stdout, "  pixelsize of input is: %d\n", pixelsize);
    unsigned long len = change_image.GetBufferLength();
    // fprintf(stdout, "Found buffer of length: %ld\n", len);
    char *buffer = new char[len];

    change_image.GetBuffer(buffer);

    //
    // Up to here everything is about DICOM but at the end we have buffer.
    // We should be able to do the same for png (16bit using libpng).
    //

    // The pixel buffer: 8 bit, 16 bit signed or 16 bit unsigned (unsigned data above 32767 was read as signed before).
    scene::Canvas canvas;
    canvas.data = buffer;
    canvas.W = xmax;
    canvas.H = ymax;
    canvas.type = bitsAllocated == 8 ? scene::Canvas::U8
                  : (pf.GetPixelRepresentation() == 1 ? scene::Canvas::I16 : scene::Canvas::U16);
    if (bitsAllocated != 8 && bitsAllocated != 16)
    {
      fprintf(stderr, "Error: this bits allocated value is not supported %d.\n", bitsAllocated);
      delete[] buffer;
      continue;
    }
    // what is max and min here? Text and backgrounds stay in this range.
    float current_image_min_value, current_image_max_value;
    {
      canvas.lo = -1e30;
      canvas.hi = 1e30;
      double mn = canvas.get(0), mx = mn;
      for (long p = 1; p < (long)xmax * ymax; p++)
      {
        double v = canvas.get(p);
        mn = std::min(mn, v);
        mx = std::max(mx, v);
      }
      current_image_min_value = mn;
      current_image_max_value = mx;
      canvas.lo = mn;
      canvas.hi = mx;
      // flat images (e.g. an empty page): use a usable range for the text
      if (bitsAllocated == 8 && canvas.hi - canvas.lo < 64)
        canvas.lo = 0, canvas.hi = 255;
      else if (canvas.hi - canvas.lo < 1)
        canvas.hi = canvas.lo + 1000;
    }

    // a random contrast change for every image (before any text is drawn)
    if (!image_contrasts.empty())
    {
      int idx = std::rand() % image_contrasts.size();
      image_contrastx = image_contrasts[idx][0] + (((1.0f * std::rand()) / (1.0f * RAND_MAX)) * (image_contrasts[idx][1] - image_contrasts[idx][0]));
      image_contrasty = image_contrasts[idx][2] + (((1.0f * std::rand()) / (1.0f * RAND_MAX)) * (image_contrasts[idx][3] - image_contrasts[idx][2]));
      if (verbose)
        fprintf(stdout, "  Selected image contrast of %f %f\n", image_contrastx, image_contrasty);
      float span = current_image_max_value - current_image_min_value;
      if (span == 0)
        span = 1.0f;
      float new_min = current_image_min_value + span * image_contrastx;
      float new_max = current_image_max_value - span * (1.0f - image_contrasty);
      for (long p = 0; p < (long)xmax * ymax; p++)
      {
        float A = (canvas.get(p) - current_image_min_value) / span;
        canvas.set(p, new_min + A * (new_max - new_min)); // clamped to the original range
      }
    }

    // draw the text of all placements (text_scene.h): lines, rotated/mirrored text, multi-line blocks.
    // Backgrounds go into both images, the text only into buffer_text; the pair differs only in the text.
    char *buffer_text = new char[len];
    memcpy(buffer_text, buffer, len);
    {
      scene::Canvas canvas_text = canvas;
      canvas_text.data = buffer_text;
      scene::FontChoice image_font;
      image_font.path = font_path;
      image_font.face = face_index;
      image_font.size = font_size;
      char name_buf[1024];
      snprintf(name_buf, sizeof(name_buf) - 1, "%s%08d.%s", batch_string.c_str(), i, target_type == "dcm" ? "dcm" : "png");
      json drawn = text_scene.draw(canvas_text, &canvas, image_font, twoclass,
                                   boost::filesystem::path(files[pickImageIdx]).filename().string(), std::string(name_buf));
      for (auto &b : drawn)
        bboxes.push_back(b);
    }

    //
    // write the image pair
    //
    dn = output;
    // struct stat buf;
    if (!(stat(dn.c_str(), &buf) == 0))
    {
      mkdir(dn.c_str(), 0777);
    }

    dn = output + "/with_text/";
    // struct stat buf;
    if (!(stat(dn.c_str(), &buf) == 0))
    {
      mkdir(dn.c_str(), 0777);
    }
    dn = output + "/without_text/";
    if (!(stat(dn.c_str(), &buf) == 0))
    {
      mkdir(dn.c_str(), 0777);
    }

    char outputfilename[1024];

    if (target_type == "dcm")
    {
      // Write the contrast adjusted buffer (before any text is drawn), so that the image pair
      // without_text/with_text differs only in the text. The with_text image is created the same way below.
      gdcm::DataElement pixeldata_without(gdcm::Tag(0x7fe0, 0x0010));
      pixeldata_without.SetByteValue(buffer, len);
      gdcm::SmartPointer<gdcm::Image> im_without = new gdcm::Image;
      im_without->SetNumberOfDimensions(2);
      im_without->SetDimension(0, xmax);
      im_without->SetDimension(1, ymax);
      im_without->SetPhotometricInterpretation(change_image.GetPhotometricInterpretation());
      im_without->GetPixelFormat().SetSamplesPerPixel(1);
      im_without->GetPixelFormat().SetBitsAllocated(change_image.GetPixelFormat().GetBitsAllocated());
      im_without->GetPixelFormat().SetBitsStored(change_image.GetPixelFormat().GetBitsStored());
      im_without->GetPixelFormat().SetHighBit(change_image.GetPixelFormat().GetHighBit());
      im_without->GetPixelFormat().SetPixelRepresentation(change_image.GetPixelFormat().GetPixelRepresentation());
      im_without->SetSlope(change_image.GetSlope());
      im_without->SetIntercept(change_image.GetIntercept());
      im_without->SetDataElement(pixeldata_without);

      gdcm::ImageWriter writer2;
      writer2.SetImage(*im_without);
      writer2.SetFile(reader.GetFile());
      snprintf(outputfilename, 1024 - 1, "%s/without_text/%s%08d.dcm", output.c_str(), batch_string.c_str(), i);
      writer2.SetFileName(outputfilename);
      if (!writer2.Write())
      {
        return 1;
      }
    }
    else
    {
      snprintf(outputfilename, 1024 - 1, "%s/without_text/%s%08d.png", output.c_str(), batch_string.c_str(), i);
      rgb16_image_t img(xmax, ymax);
      rgb16_pixel_t rgb(65535, 0, 0);
      // we should copy the values over now --- from the buffer? Or from the DICOM Image
      // fill_pixels(view(img), red);
      // stretch the intensities from 0 to max for png (0...65535)
      float pmin = current_image_min_value;
      float pmax = current_image_max_value;
      auto v = view(img);
      auto it = v.begin();
      if (bitsAllocated == 16)
      {
        signed short *bvals = (signed short *)buffer;
        while (it != v.end())
        {
          //++hist[*it];
          float pixel_val = ((1.0 * bvals[0]) - pmin) / (pmax - pmin);
          *it = rgb16_pixel_t{(short unsigned int)(pixel_val * 65535), (short unsigned int)(pixel_val * 65535), (short unsigned int)(pixel_val * 65535)};
          bvals++;
          it++;
        }
        try {
          write_view(outputfilename, const_view(img), png_tag{});
        } catch ( const std::exception&  ex ) {
          fprintf(stderr, "Error: could not write file. Disk full? (%s)\n", ex.what());
          exit(-1);
        }
      }
      else if (bitsAllocated == 8)
      {
        rgb8_image_t img8(xmax, ymax);
        auto v = view(img8);
        auto it = v.begin();
        unsigned char *bvals = (unsigned char *)buffer;
        while (it != v.end())
        {
          float pixel_val = ((1.0 * bvals[0]) - pmin) / (pmax - pmin);
          *it = rgb8_pixel_t{(unsigned char)(pixel_val * 255), (unsigned char)(pixel_val * 255), (unsigned char)(pixel_val * 255)};
          bvals++;
          it++;
        }
        try {
          write_view(outputfilename, const_view(img8), png_tag{});
        } catch ( const std::exception&  ex ) {
          fprintf(stderr, "Error: could not write file. Disk full? (%s)\n", ex.what());
          exit(-1);
        }
      }
    }
    // fprintf(stdout, "  dimensions: %d %d, len: %lu\n", xmax, ymax, len);

    // from here on the buffer is the image with text
    memcpy(buffer, buffer_text, len);
    delete[] buffer_text;

    // In rare cases none of the bounding boxes ever get written. We would still produce an output image,
    // so we need at least one empty mention of that image in the boundingBoxes file.
    if (bboxes.size() == 0)
    {
      fprintf(stderr, "Warning: empty bounding box array for image %d.\n", i);
      json bbox = json::object();
      bbox["name"] = std::string("");
      bbox["xmin"] = NAN;
      bbox["ymin"] = NAN;
      bbox["xmax"] = NAN;
      bbox["ymax"] = NAN;
      bbox["x"] = NAN;
      bbox["y"] = NAN;
      bbox["width"] = 0;
      bbox["height"] = 0;
      bbox["imagewidth"] = xmax; // of the image
      bbox["imageheight"] = ymax;
      bbox["filename_source"] = boost::filesystem::path(files[pickImageIdx]).filename().string();
      bbox["filename"] = boost::filesystem::path(outputfilename).filename().string();
      bbox["class"] = "background";
      bboxes[bboxes.size()] = bbox;
    }

    // store the bboxes as a txt file in the same directory (with_text)
    snprintf(outputfilename, 1024 - 1, "%s/with_text/%s%08d.txt", output.c_str(), batch_string.c_str(), i);
    // open this file and save all the bboxes with some number for the label
    std::ofstream myfile;
    myfile.open (outputfilename);
    for (int bidx = 0; bidx < bboxes.size(); bidx++) {
      if (bboxes[bidx]["class"] != "background") {
        int label = 0; // only one class, start with zero
        float x_01 = std::int64_t(bboxes[bidx]["x"]) / (xmax-1.0);
        float y_01 = std::int64_t(bboxes[bidx]["y"]) / (ymax-1.0);
        float w_01 = std::int64_t(bboxes[bidx]["width"]) / (xmax-1.0);
        float h_01 = std::int64_t(bboxes[bidx]["height"]) / (ymax-1.0);
        myfile << label << " " << x_01 << " " << y_01 << " " << w_01 <<  " " << h_01 << "\n";
      }
    }
    myfile.close();

    // store all the bounding boxes of the current target image
    // we could pick the same file here twice, that would overwrite the
    // older value and we end up with missing bounding boxes
    if (boundingBoxes.contains(files[pickImageIdx]))
    {
      int cc = 1;
      std::string unique_name;
      do
      {
        unique_name = files[pickImageIdx] + "_" + std::to_string(cc);
        cc++;
      } while (boundingBoxes.contains(unique_name));

      boundingBoxes[unique_name] = bboxes;
    }
    else
    {
      boundingBoxes[files[pickImageIdx]] = bboxes;
    }
    bboxCounter++;

    // now we can add the bitmap to the original data and write again
    // change_image.SetBuffer(buffer);
    // gdcm::DataElement pixeldata = change_image.GetDataElement();
    gdcm::DataElement pixeldata(gdcm::Tag(0x7fe0, 0x0010));
    pixeldata.SetByteValue(buffer, len);

    gdcm::SmartPointer<gdcm::Image> im = new gdcm::Image;
    im->SetNumberOfDimensions(2);
    im->SetDimension(0, xmax);
    im->SetDimension(1, ymax);
    im->SetPhotometricInterpretation(change_image.GetPhotometricInterpretation());
    im->GetPixelFormat().SetSamplesPerPixel(1);
    im->GetPixelFormat().SetBitsAllocated(change_image.GetPixelFormat().GetBitsAllocated());
    im->GetPixelFormat().SetBitsStored(change_image.GetPixelFormat().GetBitsStored());
    im->GetPixelFormat().SetHighBit(change_image.GetPixelFormat().GetHighBit());
    im->GetPixelFormat().SetPixelRepresentation(
        change_image.GetPixelFormat().GetPixelRepresentation());
    im->SetSlope(change_image.GetSlope());
    im->SetIntercept(change_image.GetIntercept());

    // gdcm::Image im = change_image;
    ds = reader.GetFile().GetDataSet();
    im->SetDataElement(pixeldata);
    gdcm::UIDGenerator uid;
    gdcm::Attribute<0x0008, 0x18> ss;
    ss.SetValue(uid.Generate());
    ds.Replace(ss.GetAsDataElement());

    gdcm::Attribute<0x0020, 0x000e> ss2;
    ss2.SetValue(uid.Generate());
    ds.Replace(ss2.GetAsDataElement());

    if (target_type == "dcm")
    {
      snprintf(outputfilename, 1024 - 1, "%s/with_text/%s%08d.dcm", output.c_str(), batch_string.c_str(), i);
      gdcm::ImageWriter writer;
      writer.SetImage(*im);
      writer.SetFile(reader.GetFile());
      // snprintf(outputfilename, 1024 - 1, "%s/with_text/%08d.dcm", output.c_str(), i);
      writer.SetFileName(outputfilename);
      if (!writer.Write())
      {
        return 1;
      }
    }
    else
    {
      snprintf(outputfilename, 1024 - 1, "%s/with_text/%s%08d.png", output.c_str(), batch_string.c_str(), i);
      rgb16_image_t img(xmax, ymax);
      rgb16_pixel_t rgb(65535, 0, 0);
      // we should copy the values over now --- from the buffer? Or from the DICOM Image
      // fill_pixels(view(img), red);
      // stretch the intensities from 0 to max for png (0...65535)
      float pmin = current_image_min_value;
      float pmax = current_image_max_value;
      auto v = view(img);
      auto it = v.begin();
      if (bitsAllocated == 16)
      {
        signed short *bvals = (signed short *)buffer;
        while (it != v.end())
        {
          //++hist[*it];
          float pixel_val = ((1.0 * bvals[0]) - pmin) / (pmax - pmin);
          *it = rgb16_pixel_t{(short unsigned int)(pixel_val * 65535), (short unsigned int)(pixel_val * 65535), (short unsigned int)(pixel_val * 65535)};
          bvals++;
          it++;
        }
        write_view(outputfilename, const_view(img), png_tag{});
      }
      else if (bitsAllocated == 8)
      {
        rgb8_image_t img8(xmax, ymax);
        auto v = view(img8);
        auto it = v.begin();
        unsigned char *bvals = (unsigned char *)buffer;
        while (it != v.end())
        {
          //++hist[*it];
          float pixel_val = ((1.0 * bvals[0]) - pmin) / (pmax - pmin);
          // fprintf(stdout, "Pixel value: %f %d\n", pixel_val, (unsigned char)(pixel_val*255));
          *it = rgb8_pixel_t{(unsigned char)(pixel_val * 255), (unsigned char)(pixel_val * 255), (unsigned char)(pixel_val * 255)};
          bvals++;
          it++;
        }
        write_view(outputfilename, const_view(img8), png_tag{});
      }
    }
    delete[] buffer;
  }

  // safe the boundingBoxes dataset now as well as a json
  // std::u32string res = boundingBoxes.dump(4);
  std::locale::global(std::locale(""));
  std::ofstream out(output + "/boundingBoxes.json", std::ofstream::out | std::ofstream::trunc);
  //  std::locale utf8_locale(std::locale(), new utf8cvt<false>);
  //  out.imbue(utf8_locale);
  out << std::setw(4) << boundingBoxes << std::endl;
  out.close();

  // create an annotations folder for the output path
  // only if we are exporting png we should do this:
  if (target_type == "png")
  {
    dn = output + "/annotations/";
    if (!(stat(dn.c_str(), &buf) == 0))
    {
      mkdir(dn.c_str(), 0777);
    }
    exportBoundingBoxesAsXML(boundingBoxes, dn, output + "/with_text/");
  }

  // we should also write a new style dataset.yml file
  std::ofstream out2(output + "/dataset.yaml", std::ofstream::out | std::ofstream::trunc);
  out2 << std::setw(4) << "path: " << output << std::endl;
  out2 << "train: " << "with_text/" << std::endl;
  out2 << "# No split has been performed yet, copy some of the with_text image/txt pairs to the val folder" << std::endl;
  out2 << "#val: " << "val/" << std::endl;
  out2 << "nc: 1" << std::endl;
  out2 << "names: [ 'foreground' ]" << std::endl;
  out2.close();




  // test writing png
  // rgb8_image_t img(512, 512);
  // rgb8_pixel_t red(255, 0, 0);
  // fill_pixels(view(img), red);
  // write_view("redsquare.png", const_view(img), png_tag{});

  return 0;
}

/* EOF */
