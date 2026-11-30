# Development roadmap

| Phase | Exit evidence |
| --- | --- |
| Foundation | Reproduce debug and release builds. Record the source layout, hardware targets, ABI research, and regression results. |
| Bare-metal real mode | Boot on the target CPU, handle timer and device interrupts, allocate and reclaim segmented memory, and switch between running tasks. |
| Console operating environment | Install a standalone writable root filesystem and run native libc, shell, utilities, and terminal sessions. |
| Native binary compatibility | Run unmodified executables and check their startup layout, relocations, syscalls, and process behavior. |
| Graphical foundation | Run simultaneous apps with clipped incremental redraw, working focus and input, and reusable controls. |
| Desktop and native apps | Provide a launcher, file manager, system settings, terminal, and working desktop applications with persistent data. |
| 80286 protected mode | Test user/kernel transitions, segment limits, extended memory, isolation failures, and the separate real-mode boot. |
| Networking and packages | Exercise network protocols, utilities, local and remote repositories, and interrupted package installation. |
| Native game port | Launch both campaigns from the console and desktop. Record compatibility, memory use, timing, and sound on an 80286 configuration. |
| Hardware validation and release | Test installation, boot modes, recovery, constrained RAM, repeat boots, data persistence, and reproducible release packages. |

Work is tracked in [GitHub milestones](https://github.com/cupidthecat/cupid16/milestones). See [support status](support.md) for the current evidence.
