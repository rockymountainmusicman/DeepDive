-- Umberfield Uninstaller for the Mac: asks what to remove. uninstall.sh (in this app's Resources) finds and removes the files.
-- For tests: osascript main.scpt <path of uninstall.sh> <library: keep|zip|remove> <sessions: the same> <ids or "all"> runs without questions.
property appTitle : "Umberfield Uninstaller"

on lines_of(t)
	if t is "" then return {}
	return paragraphs of t
end lines_of

on joined(theList, d)
	set {old, AppleScript's text item delimiters} to {AppleScript's text item delimiters, d}
	set t to theList as text
	set AppleScript's text item delimiters to old
	return t
end joined

on core(tool, args)
	return do shell script "/bin/bash " & quoted form of tool & " " & args
end core

on askFiles(what, howMuch)
	set r to button returned of (display dialog what & " (" & howMuch & ")" & return & return & "Keep them where they are, save them in a zip on your Desktop and then remove them, or remove them without saving?" with title appTitle buttons {"Remove", "Save in a zip", "Keep"} default button "Keep" with icon caution)
	if r is "Keep" then return "keep"
	if r is "Remove" then return "remove"
	return "zip"
end askFiles

on run argv
	set quiet to false
	try
		if (count of argv) > 3 then set quiet to true
	end try
	if quiet then
		set tool to item 1 of argv
	else
		set tool to POSIX path of (path to resource "uninstall.sh")
	end if

	-- what is here
	set found to lines_of(core(tool, "list"))
	if found is {} then
		if not quiet then display dialog "No Umberfield Audio products were found on this Mac." with title appTitle buttons {"OK"} default button 1
		return "nothing"
	end if
	set theNames to {}
	set theIds to {}
	repeat with f in found
		set {old, AppleScript's text item delimiters} to {AppleScript's text item delimiters, "|"}
		set end of theIds to text item 1 of f
		set end of theNames to text item 2 of f
		set AppleScript's text item delimiters to old
	end repeat

	-- which products
	set everything to "Everything (" & (count of theNames) & ")"
	set picked to {}
	if quiet then
		repeat with i from 1 to count of theIds
			if item 4 of argv is "all" or argv contains item i of theIds then set end of picked to item i of theIds
		end repeat
	else
		set answer to choose from list ({everything} & theNames) with title appTitle with prompt "Choose what to remove. Hold Command to pick more than one. Close your DAW first." OK button name "Next" with multiple selections allowed
		if answer is false then return "stopped"
		repeat with i from 1 to count of theIds
			if answer contains everything or answer contains item i of theNames then set end of picked to item i of theIds
		end repeat
	end if
	if picked is {} then return "stopped"
	set ids to joined(picked, " ")

	-- the user's own files
	set libChoice to "keep"
	set sesChoice to "keep"
	if quiet then
		set libChoice to item 2 of argv
		set sesChoice to item 3 of argv
	else
		set s to core(tool, "size library " & ids)
		if s is not "" then set libChoice to askFiles("Presets, rigs, NAMs and IRs", s)
		set s to core(tool, "size sessions " & ids)
		if s is not "" then set sesChoice to askFiles("Modular DAW sessions and recordings", s)
	end if
	set zipClasses to {}
	if libChoice is "zip" then set end of zipClasses to "library"
	if sesChoice is "zip" then set end of zipClasses to "sessions"

	-- the last look before anything goes
	set systemPart to core(tool, "show system " & ids)
	set ownPart to {}
	if libChoice is not "keep" then set ownPart to ownPart & lines_of(core(tool, "show library " & ids))
	if sesChoice is not "keep" then set ownPart to ownPart & lines_of(core(tool, "show sessions " & ids))
	set zipFile to ""
	if zipClasses is not {} then set zipFile to core(tool, "zipname")
	if not quiet then
		set shown to {}
		repeat with i from 1 to count of theIds
			if picked contains item i of theIds then set end of shown to item i of theNames
		end repeat
		set msg to "Remove these, with their settings?" & return & return & joined(shown, ", ")
		if ownPart is not {} then set msg to msg & return & return & "These files of yours go to the Trash:" & return & joined(ownPart, return)
		if zipFile is not "" then set msg to msg & return & return & "Saved first in:" & return & zipFile
		if button returned of (display dialog msg with title appTitle buttons {"Cancel", "Remove"} default button "Cancel" cancel button "Cancel" with icon caution) is not "Remove" then return "stopped"
	end if

	-- save, then remove. Nothing is removed if the zip could not be made or the password was not given.
	if zipFile is not "" then
		try
			with timeout of 86400 seconds
				core(tool, "zip " & quoted form of zipFile & " " & joined(zipClasses, ",") & " " & ids)
			end timeout
		on error e
			if quiet then error e
			display dialog "Nothing was removed." & return & return & e with title appTitle buttons {"OK"} default button 1 with icon stop
			return "failed"
		end try
	end if
	set problems to {}
	set asRoot to "/bin/bash " & quoted form of tool & " remove system " & ids & " 2>&1"
	try
		if quiet then
			do shell script "sudo -n " & asRoot
		else
			do shell script asRoot with administrator privileges with prompt "Umberfield Uninstaller needs your password to remove plugins and apps."
		end if
	on error e number n
		if n is -128 then return "stopped"
		set end of problems to e
	end try
	repeat with c in {"programs", "settings"}
		try
			core(tool, "remove " & c & " " & ids & " 2>&1")
		on error e
			set end of problems to e
		end try
	end repeat
	if libChoice is not "keep" then
		try
			core(tool, "remove library " & ids & " 2>&1")
		on error e
			set end of problems to e
		end try
	end if
	if sesChoice is not "keep" then
		try
			core(tool, "remove sessions " & ids & " 2>&1")
		on error e
			set end of problems to e
		end try
	end if

	-- the empty folders, and this app when no product is left (macOS may still remember the password, or asks again)
	set finishCmd to "/bin/bash " & quoted form of tool & " finish 2>&1"
	try
		if quiet then
			do shell script "sudo -n " & finishCmd
		else if core(tool, "installed") is "no" then
			do shell script finishCmd with administrator privileges
		end if
	end try

	if problems is {} then
		set msg to "Done. The Umberfield Audio products you picked are gone."
	else
		set msg to "Some things could not be removed. Close your DAW and any Umberfield app, then try again." & return & return & joined(problems, return)
	end if
	if zipFile is not "" then set msg to msg & return & return & "Your files are saved in:" & return & zipFile
	if ownPart is not {} then set msg to msg & return & return & "What you removed of your own files is in the Trash until you empty it."
	if not quiet then display dialog msg with title appTitle buttons {"OK"} default button 1
	return msg
end run
