# Role: what the test scripts need to know about the system. To include with: . tests/system.sh
# Receives: nothing.
# Produces: is_windows, root, exe, and the functions below.

is_windows=false
exe=
root=$(pwd)
if [ "$OS" = Windows_NT ]; then
    is_windows=true
    exe=.exe
    root=$(cygpath -m "$root") # C:/folder, that MSYS2 and the Windows programs both understand.
    export MSYS2_ARG_CONV_EXCL='*'            # Do not change the arguments.
    export MSYS=winsymlinks:nativestrict      # ln -s creates a real link, or fails.
fi

# skip_on_windows NAME REASON: succeeds on Windows, after saying why this test is left out.
skip_on_windows() {
    $is_windows && echo "left out on Windows: $1: $2"
}
