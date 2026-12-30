import os
import re
import sys
import platform

Import("env")

script_path = env.get('PROJECT_DIR')
MAJOR_FILE = os.path.join(script_path, 'scripts', 'version.txt')
COUNTER_FILE = os.path.join(script_path, 'scripts', 'build_counter.txt')
SETTINGS_FILE = os.path.join(script_path, 'src', 'Version.h')

def read_major():
    if os.path.exists(MAJOR_FILE):
        with open(MAJOR_FILE, 'r') as f:
            return f.read().strip()
    return "1"

def save_major(ver):
    with open(MAJOR_FILE, 'w') as f:
        f.write(ver)

def read_counter():
    if os.path.exists(COUNTER_FILE):
        with open(COUNTER_FILE, 'r') as f:
            return f.read().strip()
    return "0"

def save_counter(cnt):
    with open(COUNTER_FILE, 'w') as f:
        f.write(str(cnt))

def update_settings(ver):
    with open(SETTINGS_FILE, 'r', encoding='utf-8') as f:
        content = f.read()

    pattern = r'(#define\s+FW_VERSION\s+")[^"]+(")'
    new_content = re.sub(pattern, r'\g<1>' + ver + r'\g<2>', content)

    with open(SETTINGS_FILE, 'w', encoding='utf-8') as f:
        f.write(new_content)

def get_current_version():
    with open(SETTINGS_FILE, 'r', encoding='utf-8') as f:
        content = f.read()
    match = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', content)
    if match:
        return match.group(1)
    return ""

def main():
    new_major = read_major()
    current_counter = int(read_counter() or "0")

    current_version = get_current_version()
    if current_version:
        current_major = current_version.split('.')[0]
        if current_major != new_major:
            current_counter = 0
            print(f"Major version changed ({current_major} -> {new_major}), resetting counter")

    current_counter += 1
    new_version = f"{new_major}.{current_counter}"

    save_counter(current_counter)
    update_settings(new_version)
    print(f"Version: {new_version}")

main()