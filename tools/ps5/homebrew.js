// SPDX-License-Identifier: GPL-3.0-or-later
// The entry of ps5-payload-websrv's launcher (http://<console>:8080): the folder it lies in is the game's.
async function main() {
    const dir = window.workingDir;
    const launch = (args) => () => ({
        path: dir + '/eboot.elf',
        cwd: dir,
        args: args,
        // The run-time linker finds libvulkan.so.1 through LD_LIBRARY_PATH.
        env: {HOME: dir, LD_LIBRARY_PATH: dir}
    });
    return {
        mainText: 'Silent Hill',
        secondaryText: 'Silent Hill PC Ultimate Edition',
        onclick: launch([]),
        options: [
            {text: 'Play', onclick: launch([])},
            {text: 'Play with the second renderer (SDL GPU)', onclick: launch(['--renderer', 'sdlgpu'])}
        ]
    };
}
