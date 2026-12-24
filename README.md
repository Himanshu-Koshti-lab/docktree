# Docktree

![Docktree: Docker containers as a treemap, grouped by compose project, with the ones in trouble in the side panel](docs/screenshot.png)

See what your Docker containers and Kubernetes pods use, mark what should go,
and remove it. Docktree is a treemap for Omarchy, in the spirit of
[disktree](https://github.com/tobi/disktree): every tile's area is what it uses.

- **Containers**, grouped by compose project or kind cluster, by memory or CPU.
- **Disk**: images, volumes, build cache and the containers' own layers. A hatch
  marks space that can be had back. Layers that several images share are one tile.
- **Pods**, grouped by namespace, with their containers inside.
- **Worth a look**: what is unhealthy or stopped, or what can be cleaned up.
- **In the bar**: how many containers and pods are up, in the urgent color when
  one is in trouble, and a card with what uses the most memory.

It uses the current `docker` and `kubectl` contexts. It follows the Omarchy
theme and language, live (English and Danish so far).

## Removing

Nothing happens until you review the marked list and press Remove. Nothing is
forced: a container is stopped before it is removed and keeps its volumes, and
what Docker says is in use can't be marked. **Volumes are deleted with their
data**, and so are pods that nothing recreates; the review says so in red. A kind
cluster's nodes and static pods can't be removed from here.

## Keys

| Key | Does |
| --- | --- |
| `P` | Switch between containers and pods |
| `1` `2` `3` | Measure memory, CPU or disk |
| `←` `↑` `↓` `→` | Move between tiles at this level |
| `Tab` | Next largest tile |
| `Enter`, double click | Open the group |
| `⌫` `Esc` | Go back up |
| `Space` `X`, right click | Mark or unmark |
| `C` | Review and remove what is marked |
| `S` | Stop (asks first) or start the containers |
| `L` | Follow the logs in a terminal |
| `/` | Filter by name |
| `R` | Read everything again |
| `?` | Every key |
| `Q` | Quit |

## Install

```sh
bin/build
cmake --install build --prefix ~/.local
```

That puts Docktree in the app launcher. For the bar widget:

```sh
cp -r ~/.local/share/docktree/plugin/himanshu.docktree ~/.config/omarchy/plugins/
omarchy-shell shell reloadPlugins
omarchy bar put himanshu.docktree --section right
```

Left click opens its card, right click opens Docktree.

## Without a window

```sh
docktree status [--json]   # what is running and what uses the most memory
docktree watch             # a JSON line now and whenever something changes
```

## What it measures

- Usage is read every five seconds, and only while the window is in front or
  the card is open; disk once a minute, since Docker walks every volume. The
  bar's counts follow Docker's and Kubernetes' own events.
- CPU is in percent of one core.
- A pod's numbers come from its node's kubelet, so no metrics-server is needed,
  but the account must be allowed to read `nodes/proxy`. Its disk is what its
  containers wrote and their logs, not its volumes.
- A kind cluster's pods run inside its node containers, so the two views count
  the same memory twice between them.

## Development

`bin/test` builds and runs every test, against the made-up `docker` and
`kubectl` in `tests/fake`; `bin/test -j3` runs them at once.
