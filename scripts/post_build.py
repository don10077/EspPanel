Import("env")
import os
import shutil

def on_build_source(source, target, env):
    print("=== Building LittleFS image for data partition ===")
    
    data_dir = "data"
    output = "littlefs.bin"
    # Partition 'fs' size = 0x80000 = 512KB
    size = 0x80000
    
    if not os.path.isdir(data_dir):
        print(f"Warning: {data_dir} directory not found")
        return
    
    try:
        from littlefs import LittleFS
        from littlefs.context import UserContextWinDisk
        
        # Create temp disk file
        import tempfile
        tmpfd, tmppath = tempfile.mkstemp(suffix='.lfs')
        os.close(tmpfd)
        
        # Write initial 0xFF
        with open(tmppath, 'wb') as f:
            f.write(b'\xff' * size)
        
        # Create block device from file
        block_device = UserContextWinDisk(tmppath)
        
        # Create filesystem with config and block device
        # cache_size >= read_size and cache_size % read_size == 0
        fs = LittleFS(mount=False, block_size=4096, block_count=128,
                      read_size=4096, prog_size=4096, cache_size=4096,
                      lookahead_size=32, context=block_device)
        
        # Format the filesystem
        fs.format()
        fs.mount()
        
        # Copy files from data directory
        for root, dirs, files in os.walk(data_dir):
            for file in files:
                src = os.path.join(root, file)
                rel = os.path.relpath(src, data_dir)
                lfs_path = '/' + rel
                
                with open(src, 'rb') as f:
                    data = f.read()
                
                with fs.open(lfs_path, 'wb') as ef:
                    ef.write(data)
                print(f"  Added: {rel}")
        
        fs.unmount()
        
        # Delete to release the file lock
        del block_device
        del fs
        
        # Read and write the image
        with open(tmppath, 'rb') as f:
            img_data = f.read()
        with open(output, 'wb') as f:
            f.write(img_data)
        
        os.remove(tmppath)
        
        print(f"LittleFS image created: {output} ({size} bytes = {size // 1024}KB)")
        
    except Exception as e:
        import traceback
        traceback.print_exc()
        print(f"Error building FS image: {e}")
        # Create empty image as fallback
        with open(output, 'wb') as f:
            f.write(b'\xff' * size)
        print("Created empty image as fallback")

def on_build_firmware(source, target, env):
    # Copy littlefs.bin to the build output directory
    src_lfs = "littlefs.bin"
    if os.path.exists(src_lfs):
        dest_lfs = os.path.join(env.GetBuildDir(), "littlefs.bin")
        shutil.copy2(src_lfs, dest_lfs)
        print(f"Copied littlefs.bin to {env.GetBuildDir()}")

# env.AddPostAction("buildprog", on_build_source)  # отключено — data заливается через FTP
env.AddPostAction("createfirmware", on_build_firmware)