# PICO-8 core for ARMv5. make FAKE08=dir OBJ=dir CROSS_COMPILE=... OUT=file.so
# FAKE08 is a clone of https://github.com/jtothebell/fake-08 with its submodule z8lua.
CXX = $(CROSS_COMPILE)g++
HERE = $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
CPU = -marm -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft
F = $(OBJ)/fake-08
Z = $(F)/libs/z8lua
CFLAGS = -O2 -fPIC -fomit-frame-pointer -ffunction-sections -fdata-sections -fno-strict-aliasing -fvisibility=hidden $(CPU) \
	-std=gnu++17 -fno-rtti -DMINIZ_NO_TIME -D__LIBRETRO__ -DLODEPNG_NO_COMPILE_ENCODER \
	-I$(HERE) -I$(HERE)../../app/src -I$(F)/source -I$(Z) -I$(F)/libs/lodepng -I$(F)/libs/miniz -I$(F)/libs/simpleini
LUA = eris lapi lauxlib lbaselib lbitlib lcode lcorolib lctype ldblib ldebug ldo ldump lfunc lgc linit liolib llex lmem loadlib \
	lobject lopcodes loslib lparser lpico8lib lstate lstring lstrlib ltable ltablib ltests ltm lundump lvm lzio
SRC = Input cart emojiconversion filehelpers filter fontdata graphics hostCommonFunctions logger mathhelpers nibblehelpers \
	picoluaapi printHelper stringToDataHelpers synth vm
ALL = $(addprefix $(OBJ)/,libretro.o sound.o lodepng.o ConvertUTF.o miniz.o $(LUA:%=lua_%.o) $(SRC:%=p8_%.o))

$(OUT): $(ALL) $(HERE)link.T
	$(CXX) $(CPU) -shared -static-libstdc++ -static-libgcc -Wl,--no-undefined -Wl,--gc-sections -Wl,-z,noexecstack -Wl,--version-script=$(HERE)link.T $(ALL) -lm -o $@

# A copy with a few lines changed: see fake-08.patch
$(F)/ready: $(HERE)fake-08.patch
	mkdir -p $(OBJ)
	rm -rf $(F)
	cp -r $(FAKE08) $(F)
	cd $(F) && patch -s -p1 <$<
	touch $@
$(ALL): $(F)/ready $(HERE)pico8.h
$(OBJ)/libretro.o $(OBJ)/sound.o: $(OBJ)/%.o: $(HERE)%.cpp
	$(CXX) $(CFLAGS) -Wall -Wno-unused-function -c $< -o $@
$(OBJ)/lua_%.o: $(F)/ready
	$(CXX) $(CFLAGS) -w -c $(Z)/$*.c -o $@
$(OBJ)/p8_%.o: $(F)/ready
	$(CXX) $(CFLAGS) -w -c $(F)/source/$*.cpp -o $@
$(OBJ)/lodepng.o: $(F)/ready
	$(CXX) $(CFLAGS) -w -c $(F)/libs/lodepng/lodepng.cpp -o $@
$(OBJ)/ConvertUTF.o: $(F)/ready
	$(CXX) $(CFLAGS) -w -c $(F)/libs/simpleini/ConvertUTF.c -o $@
$(OBJ)/miniz.o: $(F)/ready
	$(CXX) $(CFLAGS) -w -c $(F)/libs/miniz/miniz.c -o $@
