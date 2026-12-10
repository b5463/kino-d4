# Running a party on KINO Roll

For the person throwing the party. No engineer needed. The steps are in the order the evening happens. Each section ends with what to do when it goes wrong.

Words used here:

- **Roll**: one event's photos.
- **Roll code**: six letters and digits, for example `ABC234`. Guests and cameras use it.
- **Host link**: your key to the roll. Only you have it.
- **Dashboard**: the page the host link opens.

---

## 1. Before the day

Do these at home. None of them can be fixed at the party.

1. **Set the camera up for Roll.** Plug the camera into a computer with a USB-C data cable. Open KINO Studio, press Connect KINO, open Roll, and follow Set up Roll. It asks for the Wi-Fi network and a setup code. Whoever runs your Roll site gives you the setup code. A camera that came set up for Roll skips this. With no Roll site at all, Roll does not work: see [For whoever runs the server](#for-whoever-runs-the-server). This is done once per camera.
2. **Save the venue's Wi-Fi on the camera.** Use the network you will have at the party. A network that opens a sign-in page in a browser does not work: the camera has no browser.
3. **Check the site opens.** On your phone, on mobile data, open your Roll site. You should see "Open a roll".

**If it goes wrong**

- Studio says the setup code was not accepted: check it with whoever gave it to you and type it again.
- The site does not open: the server is not running. Tell whoever runs it. Nothing below works until it does.

---

## 2. Start the roll

1. Open `https://<your Roll site>/host/new`. The site's first page has the link: **Start a roll**.
2. Type a name. Guests see it.
3. Optional: type a guest PIN, digits only, 4 or more. Guests type it on a number pad. Leave it empty and anyone with the roll code sees the photos.
4. Press **Start roll**.

The next page shows three things: the roll code, your host link, and how to put the camera on the roll.

### Save the host link now

The page shows the host link **once**. Press **Send to myself** and send it to your own messages or mail, or press **Copy host link** and paste it into a note. Do this before anything else.

Your browser does not keep the link. It keeps you signed in instead: 30 days on this device when **Keep me signed in on this device** is ticked (it is ticked by default). On a borrowed computer, untick it; closing the browser then signs you out.

Anyone who has the host link can hide, delete and download the photos. Do not post it where guests can see it.

**If it goes wrong**

- "Too many rolls started from this network": wait one minute and press Start roll again.
- You closed the page before saving the link, and you are still signed in: open the dashboard, open **Roll setup**, **Host access**, and press **Replace host link**. You get a new link. Save that one.
- You lost the link and you are signed in nowhere: you cannot get back in on your own. The roll keeps running and guests keep seeing photos. Whoever runs the server has to help.

---

## 3. Put the camera on the roll

The camera has no keyboard, so this step uses a computer.

1. Plug the camera into the computer with the USB-C cable.
2. Open KINO Studio and go to Roll.
3. Type the roll code and join.
4. The camera's ROLL screen now shows **SCAN TO JOIN**, a QR code and the roll code. Unplug the camera. It uploads over Wi-Fi.

Do the same for a second camera. A camera remembers its roll after a restart.

You can also start a roll from Studio instead of from the website. Studio's Roll page then has two buttons: **Copy guest link** for guests and **Copy host link** for you. Only the computer that started the roll has **Copy host link**. Press it and save the link the same way.

**If it goes wrong**

- "No Roll has that code": check the code on the dashboard and type it again. The code has no `0`, `O`, `1`, `I` or `L`.
- Ten wrong codes in a row lock joining for that camera for a while. Wait, then type the right one.
- "Roll isn't set up on this KINO": do step 1 of section 1.

---

## 4. Let guests in

All four ways open the same page.

| Way | What the guest does |
|---|---|
| Camera | Scans the QR code on the camera's ROLL screen. |
| Printed card | Scans the QR code on a card you printed from the dashboard (**Roll setup**, guest link). |
| TV | Scans the QR code on a TV showing the display page. The dashboard has the link. The TV also shows photos as they arrive. |
| Typing | Opens the site and types the roll code. |

**PIN.** Set, change or remove it on the dashboard under **Roll setup**. Changing or removing the PIN signs every guest out. They type the new PIN to get back in. Tell them before you change it.

**The roll code leaked.** Press **Regenerate guest link** on the dashboard. The old code and every old QR code stop working at once. Show guests the new one. Cameras need no change.

---

## 5. During the party

Open the dashboard: your host link, or `https://<your Roll site>/host` on a device that is signed in.

The top of the dashboard answers three questions:

- **Camera**: is the camera uploading?
- **Stuck**: is any photo stuck?
- **On this roll**: how many photos, how many guests.

A line above them says how old the numbers are, for example "Updated 12 s ago". The page re-reads every 15 seconds. If the line turns red and says the server is not answering, check your phone's connection and press **Refresh**.

"Lost the connection. Trying again." means the page cannot reach the Roll site, for example after a Wi-Fi drop or while the site restarts. Do nothing: the page keeps trying, the line goes away when it is back, and photos taken in the gap appear then. The guest page shows the same line.

### What the camera's ROLL screen says

| On the camera | What it means | What to do |
|---|---|---|
| **Online**, "Uploading, 12 to go." | Photos are leaving the camera. | Nothing. |
| **Online**, "All uploaded, 12s ago." | Everything is on the roll. | Nothing. |
| **Offline**, "3 waiting, saved on the camera." | The camera has no Wi-Fi. The photos are safe on its card. | Move closer to the Wi-Fi, or wait. They upload when Wi-Fi returns. |
| **KINO not answering** | Wi-Fi works. The Roll site does not answer. | Keep shooting. Tell whoever runs the server. Photos upload when it is back. |
| **Paused**, "Check the roll in Studio." | The roll refused this camera. Waiting does not fix it. | Keep shooting; photos stay on the card. If the dashboard shows the camera REMOVED, press **Allow camera again**. Otherwise, after the party, set Roll up on the camera again in Studio (section 1, step 1). |
| "Counting the card." | The camera has just started and is still counting. | Wait a few seconds. |

The dashboard shows the same camera states in capitals (ONLINE, OFFLINE, KINO NOT ANSWERING, UPLOAD PAUSED).

**A photo is never lost because of the network.** Every photo is saved on the camera's card first. Uploads can be late. They do not go missing.

### Remove a camera from this roll

Use this for a camera that is not yours, or should not upload to this roll.

1. Dashboard, **Roll setup**, **Camera**.
2. Press **Remove camera…** next to it, then **Remove from this roll**.

The camera stops uploading to this roll at once. Other rolls it is on are not affected. Photos already uploaded stay. Photos still on the camera stay on its card. The camera shows **Paused**, and the dashboard shows it as REMOVED. Typing the roll code on the camera again does not bring it back. To let it upload here again, press **Allow camera again** next to it.

A camera that is lost or stolen can be stopped for every roll. Give its serial to whoever runs the server. The dashboard then shows it as STOPPED. To use it again, set Roll up on it again in Studio.

---

## 6. Hide or delete a photo

On the dashboard, the section **Photos: hide or delete**.

- Tap a photo to see it large. **Previous** and **Next** step through the roll.
- **Hide from guests**: guests stop seeing it. Nothing is deleted. **Show to guests** puts it back.
- **Delete**: guests stop seeing it and it goes to the trash. **Restore** brings it back for 7 days. After 7 days it is erased for good.

The buttons under each small photo do the same things.

The filter buttons (**Hidden**, **In trash**, and so on) find photos you already acted on.

**Clear roll** (under **Roll setup**) deletes every photo at once. The same 7 days apply.

**If it goes wrong**

- "Something went wrong. Try again.": the photo is unchanged. Press the button again.
- A photo you deleted more than 7 days ago is gone. Nobody can bring it back.

---

## 7. Close the roll

Close the roll when the party is over. Guests can still look and save. No new photos are added.

1. Wait until every camera says **All uploaded**.
2. Press **Close Roll…** on the dashboard, then **Close the roll**.

Closing too early leaves the remaining photos on the camera's card. Press **Reopen Roll** and they upload.

An archived roll cannot be reopened.

---

## 8. Download all photos

1. Use a computer on Wi-Fi. A party is several gigabytes. The dashboard shows the size before you start.
2. Dashboard, **Roll setup**, **Download all**, press **Get all photos**.
3. Wait for **Ready.** Large rolls take minutes. You can close the page and come back; the dashboard picks the same ZIP up again.
4. Press **Download ZIP**. The browser saves it to your Downloads folder. You can keep using the page while it downloads.

Pressing **Get all photos** again gives you the ZIP already made if nothing changed on the roll in the last 24 hours. If photos were added, deleted or restored, it makes a new one. **Make a new ZIP** always makes a new one.

Hidden photos are in your ZIP. Deleted photos are not.

Turning off guest downloads does not stop you downloading.

**If it goes wrong**

- "Queued" for more than five minutes: the Roll site is not making ZIPs. Tell whoever runs it. Press **Stop waiting**; nothing is lost.
- "The ZIP failed": press **Get all photos** again.
- "That ZIP is no longer stored": press **Get all photos** to make it again.
- The download stops halfway: press **Download ZIP** again.

---

## 9. Lost or shared the host link

- **You are still signed in on some device.** Dashboard, **Roll setup**, **Host access**, **Replace host link**. The old link stops working at once, for everyone. Other signed-in devices are signed out. The device you pressed it on stays signed in. Save the new link.
- **Someone has the link who should not.** Do the same. Their link stops working at once, and so does any device they signed in on.
- **You are signed in nowhere and have no link.** Whoever runs the server has to help. There is no email and no account to recover it from.

**Sign out.** Dashboard, **Roll setup**, **Host access**, **Sign out**. Do this on any device that is not yours. The host link still works afterwards.

---

## 10. How long photos are kept

Tell guests this plainly. They will ask.

- **A photo you delete** is erased 7 days later. Until then you can restore it.
- **Everything else stays** until you delete it, unless the site has an automatic clean-up set.
- **Automatic clean-up.** Whoever runs the server can set a number of days. When it is set, the photos of a closed roll go to the trash that many days after the roll was closed, and are erased 7 days after that. A roll that is still live is never touched. When it is not set, nothing is removed automatically. Ask whoever runs the server which it is, before you promise guests anything.
- **To remove a roll's photos yourself:** **Clear roll** on the dashboard. They are erased 7 days later.
- **Photos on the camera's card** are not touched by any of this. Delete them on the camera or the computer.

---

## For whoever runs the server

Technical detail the host does not need:

- A lost or stolen camera is stopped with `POST /api/studio/devices/revoke` and its serial.
- The automatic clean-up in section 10 is `ROLL_RETENTION_DAYS`.
- Guest PINs set from the website are digits only, 4 to 64. The API itself accepts any 4 to 64 characters, so a PIN set some other way may contain letters; the guest PIN screen still accepts it.
- Starting a roll from the website calls `POST /api/host/rolls`. It needs no token and is limited to 6 a minute per address. Registering a camera is what `PROVISIONING_TOKEN` gates; that is the "setup code" in section 1.
- The host session is an httpOnly cookie set by `POST /api/host/session`. The browser stores no token. See "The host session cookie" in [`apps/api/README.md`](../../apps/api/README.md).
- Replacing a host link, removing a camera from a roll, allowing it again, and the retention sweep each write a row to `audit_events`.
- `ROLL_RETENTION_DAYS` is read by the worker. Unset, blank or `0` turns it off. See [`infra/README.md`](../../infra/README.md).
- A host with no link and no session is recovered by hand, against the database. There is no route for it.

## Related

- [Roll device contract](ROLL_DEVICE_CONTRACT.md): what the camera does on the wire.
- [Troubleshooting](../TROUBLESHOOTING.md): the "photos are not appearing" ladder.
- [Event-day runbook](../runbooks/event-day.md): for the operator of the server.
- [Infrastructure](../../infra/README.md): deployment, backups, restore.
