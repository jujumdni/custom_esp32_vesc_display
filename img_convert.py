import os
from PIL import Image

def convert_to_c_array(filepath, output_dir):
    filename = os.path.basename(filepath)
    name, ext = os.path.splitext(filename)
    # Sanitize name
    name = name.replace("-", "_").replace(" ", "_").lower()
    
    c_filename = f"img_{name}.c"
    var_name = f"img_{name}"
    
    print(f"Converting {filename} to {c_filename}...")
    
    try:
        img = Image.open(filepath)
        
        # Resize to max 48x48 while maintaining aspect ratio
        max_size = (48, 48)
        img.thumbnail(max_size, Image.Resampling.LANCZOS)
        
        img = img.convert("RGBA")
        width, height = img.size
        print(f"Resized to {width}x{height}")
        
        data = []
        
        # We need to match LVGL's Expectation
        # LV_IMG_CF_TRUE_COLOR_ALPHA
        # LV_COLOR_DEPTH 16
        # LV_COLOR_16_SWAP 1
        
        for y in range(height):
            for x in range(width):
                r, g, b, a = img.getpixel((x, y))
                
                # RGB565 packing
                # R: 5 bits, G: 6 bits, B: 5 bits
                # val = RRRRRGGGGGGBBBBB
                val = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
                
                # Split into bytes
                low = val & 0xFF
                high = (val >> 8) & 0xFF
                
                # With SWAP=1, we usually want the 16-bit word in memory to be swapped relative to Native LE.
                # Native LE stores 0x1234 as 34 12.
                # If we want it to look swapped (12 34) in memory, we simply write High then Low.
                # data.append(low) # byte 0
                # data.append(high) # byte 1
                
                # Wait, if we simply write little endian (Low, High), then 0x1234 -> 34 12.
                # If the system swaps it back on read, we assume standard encoding?
                # Actually, LVGL SWAP usually applies to valid drawing.
                # Let's write standard Low, High (Little Endian).
                # If colors are inverted, we flip this.
                # Standard RGB565 C array usually: Low, High. 
                # Let's stick to Low, High. If colors look weird (Blue/Red swapped or Green split), we change.
                # BUT, `LV_COLOR_16_SWAP 1` is specifically for SPI displays that need Big Endian bytes.
                # So we PROBABLY want [High, Low] in the byte stream.
                # Let's try High, Low.
                
                data.append(high)
                data.append(low)
                data.append(a)

        with open(os.path.join(output_dir, c_filename), "w") as f:
            f.write(f'#include "lvgl.h"\n\n')
            f.write(f'#ifndef LV_ATTRIBUTE_MEM_ALIGN\n#define LV_ATTRIBUTE_MEM_ALIGN\n#endif\n\n')
            
            # Write data
            f.write(f'const LV_ATTRIBUTE_MEM_ALIGN LV_ATTRIBUTE_LARGE_CONST uint8_t {var_name}_map[] = {{\n')
            for i in range(0, len(data), 12):
                chunk = data[i:i+12]
                f.write("  " + ", ".join(f"0x{b:02x}" for b in chunk) + ",\n")
            f.write('};\n\n')
            
            # Write descriptor
            f.write(f'const lv_img_dsc_t {var_name} = {{\n')
            f.write(f'  .header.always_zero = 0,\n')
            f.write(f'  .header.w = {width},\n')
            f.write(f'  .header.h = {height},\n')
            f.write(f'  .data_size = {len(data)},\n')
            f.write(f'  .header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA,\n')
            f.write(f'  .data = {var_name}_map,\n')
            f.write('};\n')
            
    except Exception as e:
        print(f"Error converting {filename}: {e}")

assets_dir = "assets"
output_dir = "src"

if not os.path.exists(assets_dir):
    print("Assets dir not found")
else:
    files = [f for f in os.listdir(assets_dir) if f.lower().endswith(".png")]
    print(f"Found {len(files)} png files")
    for f in files:
        convert_to_c_array(os.path.join(assets_dir, f), output_dir)
