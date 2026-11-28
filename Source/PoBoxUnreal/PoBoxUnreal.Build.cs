using System;
using System.Diagnostics;
using UnrealBuildTool;

public class PoBoxUnreal : ModuleRules
{
	public PoBoxUnreal(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "URLab" });
		PrivateDependencyModuleNames.AddRange(new string[] { "NNE", "Json", "InputCore", "Slate", "SlateCore", "IKRig", "AnimGraphRuntime", "RenderCore", "RHI" });

		// Version stamp (fleet rule: YYMMDD, lower-right corner): UTC date of the HEAD commit, else today (UTC).
		string Stamp = DateTime.UtcNow.ToString("yyMMdd");
		try
		{
			var Git = Process.Start(new ProcessStartInfo("git", "log -1 --format=%ct")
				{ WorkingDirectory = ModuleDirectory, RedirectStandardOutput = true, RedirectStandardError = true, UseShellExecute = false, CreateNoWindow = true });
			string Out = Git.StandardOutput.ReadToEnd().Trim();
			Git.WaitForExit();
			long Secs;
			if (Git.ExitCode == 0 && long.TryParse(Out, out Secs)) Stamp = DateTimeOffset.FromUnixTimeSeconds(Secs).UtcDateTime.ToString("yyMMdd");
		}
		catch (Exception) {}
		PublicDefinitions.Add("POBOX_BUILD_VERSION=\"" + Stamp + "\"");
	}
}
