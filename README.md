# Docktree

![Docktree: Docker containers as a treemap, grouped by compose project, with the ones in trouble in the side panel](docs/screenshot.png)

See what your Docker containers and Kubernetes pods use, mark what should go,
and remove it. Docktree is a treemap for Omarchy, in the spirit of
[disktree](https://github.com/tobi/disktree): every tile's area is what it uses.

- **Containers**, grouped by compose project or kind cluster, by memory or CPU.
- **Disk**: images, volumes, build cache and the containers' own layers. A hatch
  marks space that can be had back. Layers that several images share are one tile.
- **Pods**, grouped by namespace, with their containers inside.
- **Port forwards**: open a pod's port on this machine with `F`, and see which are
  forwarded already and where, including by a `kubectl port-forward` in a terminal.
- **Worth a look**: what is unhealthy or stopped, or what can be cleaned up.
- **In the bar**: how many containers and pods are up, in the urgent color when
  one is in trouble, and a card with what uses the most memory.

It uses the current `docker` and `kubectl` contexts. It follows the Omarchy
theme and language, live (English and Danish so far).

## Removing

![The review: which Docker it is, and what is removed, each with its identity](docs/review.png)

Nothing happens until you review the marked list and press **Remove**. The review
names the Docker or cluster and its address, and says exactly which one each item
is: a container's or image's ID, a pod's UID, when a volume was made.

- Nothing is forced: a container is stopped before it is removed and keeps its
  volumes, and what Docker says is in use can't be marked.
- **Volumes are deleted with their data**, and so are pods that nothing recreates;
  the review says so in red.
- A kind cluster's nodes and static pods can't be removed from here.
- What you agree to is held to that address and that identity. Both are checked
  again right before each command, and a pod's UID by the cluster itself as it deletes.
- If the context, the daemon or the item is another one by then, it is left alone
  and unmarked. To remove it you mark and review it again.
- Only a Docker at a local socket can be changed. One reached over TCP or SSH is
  look only: containers there aren't stopped, started or removed.
- Docker has no such check of its own for a volume or an image's tag, so between
  Docktree's check and the removal there is a moment in which one could change.

## Port forwards

![A pod with one port forwarded by Docktree and another by a terminal, each with its local port](docs/port-forward.png)

Press `F` on a pod, or **Forward** beside one of its ports, and pick the local
port; a free one is suggested. The panel then says `localhost:8080`, with **Open**
and **Stop**, and the pod's tile shows the port.

![The dialog that asks for the port in the pod and the one on this machine](docs/forward-dialog.png)

- It listens on `127.0.0.1` only, so nothing else on the network can reach it.
- When a Deployment replaces the pod, the forward moves to the new one and keeps
  its local port. It waits two minutes for that before giving up.
- It goes on when Docktree's window closes. Open Docktree again to see it and
  **Stop** it; logging out stops it too.
- Forwards started elsewhere, to a pod, Service, Deployment or StatefulSet, are
  shown but not stopped from here. A Service with several pods shows on each,
  since kubectl doesn't say which one it picked.
- kubectl forwards TCP only.

## Without kubectl

Docktree then reads the pods of a running kind cluster through the kubectl inside
its control-plane container. They are info only: no forwards, logs or removing.

![A pod's details with no actions, since kubectl isn't installed](docs/without-kubectl.png)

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
| `F` | Forward a port to the pod |
| `L` | Follow the logs in a terminal |
| `/` | Filter by name |
| `R` | Read everything again |
| `?` | Every key |
| `Q` | Quit |

## Install

Docktree is an app and a bar widget that shows what the app finds. Everything the
build needs is part of Omarchy.

**The app**, in a folder of your choice:

```sh
git clone https://github.com/Himanshu-Koshti-lab/docktree
cd docktree
bin/build
cmake --install build --prefix ~/.local
```

That puts Docktree in the app launcher and `docktree` in `~/.local/bin`.

**The bar widget**:

```sh
omarchy plugin add https://github.com/Himanshu-Koshti-lab/docktree.git --enable
```

Left click opens its card, right click opens Docktree. Without the app the widget
says so and links here; it never installs anything itself.

### Update

`git pull` in the app's folder and run its last two commands again, then
`omarchy plugin update himanshu.docktree`. Update the app first: the widget needs
one at least as new as itself.

### Remove

```sh
omarchy plugin remove himanshu.docktree
xargs rm < build/install_manifest.txt    # in the app's folder
```

Neither keeps settings or data anywhere else.

## What it needs and what it contacts

- **To build**: a C++ compiler, CMake, and Qt 6 (base, declarative, svg, wayland).
- **To show anything**: `docker`, `kubectl` or both, set up for your user. It never
  asks for root, and never installs or downloads anything.
- **The bar widget asks this machine only.** It starts with your desktop, so by
  default it talks to Docker only through a local socket, and to a cluster only at
  a loopback address such as `127.0.0.1`, with no proxy or login helper in the
  kubeconfig. That covers kind and other clusters that run on this machine.
  Anything else is not contacted, and the card says so.
- To have the bar follow a remote Docker or cluster too:
  `omarchy bar set himanshu.docktree remote true --json`. It then uses the current
  `docker` and `kubectl` contexts, whatever they lead to, for as long as the bar runs.
- **The app's window** uses the current `docker` and `kubectl` contexts, as those
  commands do themselves. It changes something only when you ask it to.
- The widget only reads. It never stops, starts or removes anything.
- Nothing is sent anywhere else.

## Without a window

```sh
docktree status [--json]   # what is running and what uses the most memory
docktree watch             # a JSON line now and whenever something changes
```

With `--local`, both leave alone what isn't on this machine.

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
`kubectl` in `tests/fake`; `bin/test -j4` runs them at once.
